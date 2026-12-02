// Diffuse une caméra passthrough du Quest 3 / 3S en MJPEG sur http://<ip-quest>:<port>/
//   - chaque image porte un en-tête "X-Frame-Id" ; le casque mémorise où était la caméra
//     (dans le monde) au moment de la prise de vue, pour placer la 3D quand la pose revient ;
//   - http://<ip-quest>:<port>/calib.yaml donne la matrice K de la caméra au format OpenCV.
//
// Utilise la Passthrough Camera API de Meta (Horizon OS v74+) via WebCamTexture, et l'API
// Camera2 d'Android pour la calibration (LENS_INTRINSIC_CALIBRATION) et la position de la
// caméra sur le casque (LENS_POSE_*).

using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using UnityEngine;
using UnityEngine.Android;
using UnityEngine.Experimental.Rendering;

public class QuestCameraStreamer : MonoBehaviour
{
    [Header("Réseau")]
    public int port = 8080;

    public enum Eye { Left, Right }

    [Header("Caméra")]
    [Tooltip("Caméra passthrough utilisée (choisie d'après sa position sur le casque)")]
    public Eye eye = Eye.Left;
    [Tooltip("-1 = automatique. Sinon index forcé dans WebCamTexture.devices (voir les logs)")]
    public int cameraIndexOverride = -1;
    [Tooltip("Résolutions du Quest 3 : 1280x960, 1280x1280, 1728x1728 (la plus proche est choisie)")]
    public int width = 1280;
    public int height = 960;
    public int maxFps = 30;
    [Range(10, 100)] public int jpegQuality = 75;
    [Tooltip("À cocher si l'image arrive à l'envers sur le PC")]
    public bool flipVertical = false;

    [Header("Position de la caméra")]
    [Tooltip("Tête (caméra Unity). Vide = Camera.main")]
    public Transform head;
    [Tooltip("Retard de la caméra (s) : la pose de tête utilisée est celle d'il y a ce temps. " +
             "À augmenter si la 3D glisse quand on tourne la tête.")]
    [Range(0f, 0.2f)] public float captureLatency = 0.03f;
    [Tooltip("À cocher si la 3D est décalée verticalement d'un angle constant (sens de LENS_POSE_ROTATION)")]
    public bool invertLensRotation = false;

    public bool IsStreaming => cam != null && cam.isPlaying;
    public int ClientCount => clientCount;
    public bool HasLensPose { get; private set; }

    const string HeadsetCameraPermission = "horizonos.permission.HEADSET_CAMERA";
    const string Boundary = "revaframe";
    const int PoseHistoryFrames = 120;

    WebCamTexture cam;
    Color32[] captureBuffer;
    float lastCapture;

    // Calibration (lue via Camera2)
    Vector3 lensPosition = Vector3.zero;          // caméra dans le repère de la tête (Unity)
    Quaternion lensRotation = Quaternion.identity;
    float[] sensorIntrinsics;                     // fx, fy, cx, cy, s pour tout le capteur
    Vector2Int sensorSize;
    volatile string calibYaml;

    // Pose de la caméra pour chaque image envoyée
    int nextFrameId;
    readonly Dictionary<int, Pose> capturePoses = new Dictionary<int, Pose>();
    readonly Queue<int> captureOrder = new Queue<int>();
    readonly Queue<(float time, Pose pose)> headHistory = new Queue<(float, Pose)>();

    // Encodage JPEG dans un thread pour ne pas faire chuter le framerate du casque
    readonly object encodeLock = new object();
    Color32[] toEncode;
    int toEncodeW, toEncodeH, toEncodeId;
    Thread encodeThread;

    // Dernier JPEG prêt à être envoyé
    readonly object frameLock = new object();
    byte[] latestJpeg;
    int latestId = -1;

    TcpListener listener;
    Thread acceptThread;
    volatile bool running;
    int clientCount;

    /// Où était la caméra (repère monde) quand l'image frameId a été prise.
    public bool TryGetCapturePose(int frameId, out Pose pose) => capturePoses.TryGetValue(frameId, out pose);

    IEnumerator Start()
    {
        if (head == null && Camera.main != null) head = Camera.main.transform;

        // 1) Permissions (une popup s'affiche au premier lancement)
        var needed = new List<string>();
        foreach (var p in new[] { Permission.Camera, HeadsetCameraPermission })
            if (!Permission.HasUserAuthorizedPermission(p)) needed.Add(p);
        if (needed.Count > 0)
        {
            Permission.RequestUserPermissions(needed.ToArray());
            float t0 = Time.time;
            while (!(Permission.HasUserAuthorizedPermission(Permission.Camera) &&
                     Permission.HasUserAuthorizedPermission(HeadsetCameraPermission)))
            {
                if (Time.time - t0 > 30f)
                {
                    Debug.LogError("[ReVA] Permission caméra refusée. Paramètres > Applications > ReVA > Autorisations.");
                    yield break;
                }
                yield return null;
            }
        }

        // 2) Les caméras n'apparaissent qu'après l'accord des permissions
        float t1 = Time.time;
        while (WebCamTexture.devices.Length == 0)
        {
            if (Time.time - t1 > 5f)
            {
                Debug.LogError("[ReVA] Aucune caméra trouvée (Quest 3/3S avec Horizon OS v74+ requis).");
                yield break;
            }
            yield return null;
        }
        var devices = WebCamTexture.devices;
        int idx = SelectCamera(devices.Length);
        if (idx < 0) yield break;

        cam = new WebCamTexture(devices[idx].name, width, height, maxFps);
        cam.Play();
        while (cam.width <= 16) yield return null;  // taille réelle connue après la 1re image
        calibYaml = BuildCalibYaml(cam.width, cam.height);
        Debug.Log($"[ReVA] Caméra '{devices[idx].name}' démarrée en {cam.width}x{cam.height}");

        // 3) Encodeur + serveur HTTP
        running = true;
        encodeThread = new Thread(EncodeLoop) { IsBackground = true, Name = "ReVA-encode" };
        encodeThread.Start();

        listener = new TcpListener(IPAddress.Any, port);
        listener.Start();
        acceptThread = new Thread(AcceptLoop) { IsBackground = true, Name = "ReVA-http" };
        acceptThread.Start();
        Debug.Log($"[ReVA] Flux caméra : http://{NetworkInfo.LocalIPv4()}:{port}/");
    }

    // ---------- Calibration via Camera2 ----------

    // Le Quest expose aussi une caméra "avatar" (id 1, vers l'avant mais virtuelle) et des
    // flux combinés (60, 70). Les caméras passthrough (50 = gauche, 51 = droite) sont celles
    // qui ont une position sur le casque : on choisit celle du bon côté.
    // L'ordre de WebCamTexture.devices suit celui de CameraManager.getCameraIdList().
    int SelectCamera(int deviceCount)
    {
        try
        {
            using var unityPlayer = new AndroidJavaClass("com.unity3d.player.UnityPlayer");
            using var activity = unityPlayer.GetStatic<AndroidJavaObject>("currentActivity");
            using var manager = activity.Call<AndroidJavaObject>("getSystemService", "camera");
            using var keys = new AndroidJavaClass("android.hardware.camera2.CameraCharacteristics");
            string[] ids = manager.Call<string[]>("getCameraIdList");

            int chosen = -1;
            for (int i = 0; i < Mathf.Min(deviceCount, ids.Length); i++)
            {
                using var chars = manager.Call<AndroidJavaObject>("getCameraCharacteristics", ids[i]);
                float[] t = GetFloatArray(chars, keys, "LENS_POSE_TRANSLATION");
                string where = t == null ? "pas de position" : $"x = {t[0]:F3} m";
                Debug.Log($"[ReVA] Caméra {i} (Camera2 id {ids[i]}) : {where}");
                bool rightSide = t != null && (eye == Eye.Left ? t[0] < 0 : t[0] > 0);
                if (cameraIndexOverride < 0 ? (chosen < 0 && rightSide) : i == cameraIndexOverride)
                    chosen = i;
            }
            if (chosen < 0)
            {
                Debug.LogError("[ReVA] Caméra passthrough introuvable (voir la liste ci-dessus)");
                return -1;
            }
            using (var chars = manager.Call<AndroidJavaObject>("getCameraCharacteristics", ids[chosen]))
                ReadCalibration(chars, keys, ids[chosen]);
            return chosen;
        }
        catch (Exception e)
        {
            Debug.LogError($"[ReVA] Lecture Camera2 impossible : {e.Message}");
            return Mathf.Clamp(cameraIndexOverride, 0, deviceCount - 1);
        }
    }

    void ReadCalibration(AndroidJavaObject chars, AndroidJavaClass keys, string id)
    {
        float[] t = GetFloatArray(chars, keys, "LENS_POSE_TRANSLATION");
        float[] q = GetFloatArray(chars, keys, "LENS_POSE_ROTATION");
        if (t != null && q != null && t.Length >= 3 && q.Length >= 4)
        {
            // Repère capteur Android S : X droite, Y haut, Z vers l'arrière (vers les yeux).
            // Repère caméra C (LENS_POSE_ROTATION = rotation S -> C) : X droite, Y bas, Z optique.
            // Repère Unity : X droite, Y haut, Z devant.  v_S = D v_tête, v_Unity = F v_C
            // => rotation caméra -> tête (Unity) : M = D R^T F, D = diag(1,1,-1), F = diag(1,-1,1)
            lensPosition = new Vector3(t[0], t[1], -t[2]);
            Matrix4x4 R = Matrix4x4.Rotate(new Quaternion(q[0], q[1], q[2], q[3]));
            if (!invertLensRotation) R = R.transpose;
            var D = Matrix4x4.Scale(new Vector3(1, 1, -1));
            var F = Matrix4x4.Scale(new Vector3(1, -1, 1));
            Matrix4x4 M = D * R * F;
            lensRotation = Quaternion.LookRotation(M.GetColumn(2), M.GetColumn(1));
            HasLensPose = true;

            Vector3 fwd = lensRotation * Vector3.forward;
            Debug.Log($"[ReVA] Caméra {id} sur le casque : pos {lensPosition.ToString("F3")} m, " +
                      $"regarde {Mathf.Asin(-fwd.y) * Mathf.Rad2Deg:F1}° vers le bas");
        }
        else Debug.LogWarning("[ReVA] LENS_POSE indisponible : caméra supposée au centre de la tête");

        sensorIntrinsics = GetFloatArray(chars, keys, "LENS_INTRINSIC_CALIBRATION");
        using (var key = keys.GetStatic<AndroidJavaObject>("SENSOR_INFO_PRE_CORRECTION_ACTIVE_ARRAY_SIZE"))
        using (var rect = chars.Call<AndroidJavaObject>("get", key))
            if (rect != null) sensorSize = new Vector2Int(rect.Call<int>("width"), rect.Call<int>("height"));
        if (sensorIntrinsics != null)
            Debug.Log($"[ReVA] Intrinsèques capteur {sensorSize.x}x{sensorSize.y} : " +
                      string.Join(", ", Array.ConvertAll(sensorIntrinsics, v => v.ToString("F1", CultureInfo.InvariantCulture))));
    }

    static float[] GetFloatArray(AndroidJavaObject chars, AndroidJavaClass keys, string name)
    {
        using var key = keys.GetStatic<AndroidJavaObject>(name);
        using var value = chars.Call<AndroidJavaObject>("get", key);
        if (value == null) return null;
        return AndroidJNIHelper.ConvertFromJNIArray<float[]>(value.GetRawObject());
    }

    // K pour l'image réellement envoyée : le Quest recadre le capteur au centre (même
    // rapport largeur/hauteur que l'image), puis le met à l'échelle.
    string BuildCalibYaml(int w, int h)
    {
        if (sensorIntrinsics == null || sensorIntrinsics.Length < 4 || sensorSize.x == 0) return null;
        float sx = (float)w / sensorSize.x, sy = (float)h / sensorSize.y;
        float m = Mathf.Max(sx, sy);
        float cropW = sensorSize.x * sx / m, cropH = sensorSize.y * sy / m;
        float cropX = (sensorSize.x - cropW) * 0.5f, cropY = (sensorSize.y - cropH) * 0.5f;
        float scale = w / cropW;
        float fx = sensorIntrinsics[0] * scale, fy = sensorIntrinsics[1] * scale;
        float cx = (sensorIntrinsics[2] - cropX) * scale, cy = (sensorIntrinsics[3] - cropY) * scale;

        var c = CultureInfo.InvariantCulture;
        return "%YAML:1.0\n---\n" +
               $"image_width: {w}\nimage_height: {h}\n" +
               "camera_matrix: !!opencv-matrix\n   rows: 3\n   cols: 3\n   dt: d\n" +
               $"   data: [ {fx.ToString(c)}, 0., {cx.ToString(c)}, 0., {fy.ToString(c)}, {cy.ToString(c)}, 0., 0., 1. ]\n" +
               "distortion_coefficients: !!opencv-matrix\n   rows: 1\n   cols: 5\n   dt: d\n" +
               "   data: [ 0., 0., 0., 0., 0. ]\n";
    }

    // ---------- Capture ----------

    void Update()
    {
        if (head != null)
        {
            headHistory.Enqueue((Time.time, new Pose(head.position, head.rotation)));
            while (headHistory.Count > 0 && Time.time - headHistory.Peek().time > 0.5f) headHistory.Dequeue();
        }

        if (cam == null || !cam.isPlaying || !cam.didUpdateThisFrame) return;
        if (clientCount == 0) return;                       // personne ne regarde : on n'encode rien
        if (Time.time - lastCapture < 1f / maxFps) return;
        lastCapture = Time.time;

        int id = nextFrameId++;
        RecordCapturePose(id);

        int w = cam.width, h = cam.height;
        if (captureBuffer == null || captureBuffer.Length != w * h) captureBuffer = new Color32[w * h];
        cam.GetPixels32(captureBuffer);

        lock (encodeLock)
        {
            // échange de buffers : si l'encodeur est en retard, l'image précédente est sautée
            (toEncode, captureBuffer) = (captureBuffer, toEncode);
            toEncodeW = w; toEncodeH = h; toEncodeId = id;
            Monitor.Pulse(encodeLock);
        }
    }

    void RecordCapturePose(int id)
    {
        // Pose de la tête il y a captureLatency secondes
        Pose headPose = head != null ? new Pose(head.position, head.rotation) : Pose.identity;
        float target = Time.time - captureLatency;
        foreach (var (time, pose) in headHistory)
        {
            headPose = pose;
            if (time >= target) break;
        }
        var camPose = new Pose(headPose.position + headPose.rotation * lensPosition,
                               headPose.rotation * lensRotation);

        capturePoses[id] = camPose;
        captureOrder.Enqueue(id);
        while (captureOrder.Count > PoseHistoryFrames) capturePoses.Remove(captureOrder.Dequeue());
    }

    void EncodeLoop()
    {
        Color32[] work = null;
        while (running)
        {
            int w, h, id;
            lock (encodeLock)
            {
                while (running && toEncode == null) Monitor.Wait(encodeLock);
                if (!running) return;
                (work, toEncode) = (toEncode, work);
                w = toEncodeW; h = toEncodeH; id = toEncodeId;
            }
            if (flipVertical)
            {
                for (int y = 0; y < h / 2; y++)
                    for (int x = 0, a = y * w, b = (h - 1 - y) * w; x < w; x++, a++, b++)
                        (work[a], work[b]) = (work[b], work[a]);
            }
            byte[] jpg = ImageConversion.EncodeArrayToJPG(work, GraphicsFormat.R8G8B8A8_UNorm,
                                                         (uint)w, (uint)h, 0, jpegQuality);
            lock (frameLock)
            {
                latestJpeg = jpg;
                latestId = id;
                Monitor.PulseAll(frameLock);
            }
        }
    }

    // ---------- Serveur HTTP ----------

    void AcceptLoop()
    {
        while (running)
        {
            TcpClient client;
            try { client = listener.AcceptTcpClient(); }
            catch (Exception) { return; }  // listener arrêté
            new Thread(() => ServeClient(client)) { IsBackground = true, Name = "ReVA-client" }.Start();
        }
    }

    void ServeClient(TcpClient client)
    {
        bool counted = false;
        try
        {
            client.NoDelay = true;
            client.SendTimeout = 3000;
            var stream = client.GetStream();

            var req = new byte[4096];
            stream.ReadTimeout = 2000;
            int n = 0;
            try { n = stream.Read(req, 0, req.Length); } catch (Exception) { }
            string request = Encoding.ASCII.GetString(req, 0, n);

            if (request.StartsWith("GET /calib.yaml"))
            {
                string yaml = calibYaml;
                if (yaml == null)
                {
                    Write(stream, "HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\n\r\n");
                    return;
                }
                var body = Encoding.ASCII.GetBytes(yaml);
                Write(stream, $"HTTP/1.0 200 OK\r\nContent-Type: text/yaml\r\nContent-Length: {body.Length}\r\n\r\n");
                stream.Write(body, 0, body.Length);
                return;
            }

            Interlocked.Increment(ref clientCount);
            counted = true;
            Debug.Log($"[ReVA] Client caméra connecté : {client.Client.RemoteEndPoint}");
            Write(stream, "HTTP/1.0 200 OK\r\n" +
                          "Cache-Control: no-cache\r\n" +
                          "Connection: close\r\n" +
                          $"Content-Type: multipart/x-mixed-replace; boundary={Boundary}\r\n\r\n");

            int sent = -1;
            while (running && client.Connected)
            {
                byte[] jpg;
                int id;
                lock (frameLock)
                {
                    while (running && latestId == sent) Monitor.Wait(frameLock, 1000);
                    if (!running) break;
                    jpg = latestJpeg;
                    id = sent = latestId;
                }
                if (jpg == null) continue;
                Write(stream, $"--{Boundary}\r\nContent-Type: image/jpeg\r\nContent-Length: {jpg.Length}\r\n" +
                              $"X-Frame-Id: {id}\r\n\r\n");
                stream.Write(jpg, 0, jpg.Length);
                Write(stream, "\r\n");
            }
        }
        catch (Exception) { /* client parti */ }
        finally
        {
            client.Close();
            if (counted)
            {
                Interlocked.Decrement(ref clientCount);
                Debug.Log("[ReVA] Client caméra déconnecté");
            }
        }
    }

    static void Write(NetworkStream s, string text)
    {
        var b = Encoding.ASCII.GetBytes(text);
        s.Write(b, 0, b.Length);
    }

    void OnDestroy()
    {
        running = false;
        lock (encodeLock) Monitor.PulseAll(encodeLock);
        lock (frameLock) Monitor.PulseAll(frameLock);
        try { listener?.Stop(); } catch (Exception) { }
        if (cam != null) cam.Stop();
    }
}
