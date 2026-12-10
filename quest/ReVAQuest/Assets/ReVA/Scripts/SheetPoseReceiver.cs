// Reçoit la pose de la feuille calculée par le PC (src/headset.cpp, port 8081) et place
// l'objet "Sheet" dans le monde, par-dessus le passthrough.
//
// Message (une ligne) : P <frameId> <trouvée 0/1> <R 3x3, ligne par ligne> <t en m>
// Image du jeu (même rendu que la fenêtre du PC) : T <l> <h> <zone l m> <zone h m> <octets>
// suivi du PNG, transmis à ScreenMirrorView. Son (A, W, C, S) : voir HeadsetAudio.
// Mode VR : V <0/1> (touche B ou option --vr du PC). En VR, la skybox (assets/skybox.png,
// importée par ReVAProjectSetup dans Resources/ReVASkybox) remplace le passthrough.
// R, t : repère feuille -> repère caméra, convention OpenCV (X droite, Y bas, Z devant).
// Dans l'autre sens, les manettes pilotent le menu du PC : K <U|D|L|R|E|B|M> (stick
// haut/bas/gauche/droite, A/X ou gâchette = valider, B/Y = retour, bouton menu = menu).
//
// Repère de "Sheet" : X = grand côté de la feuille, Z = normale (vers la caméra), Y = -Y OpenCV.
// Son enfant "Content" est tourné pour que son +Y soit la normale de la feuille : on y pose
// la 3D comme sur un sol (X = grand côté, Y = haut, Z = petit côté).

using System;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Collections.Generic;
using System.Threading;
using UnityEngine;
using UnityEngine.XR;

public class SheetPoseReceiver : MonoBehaviour
{
    [Header("Réseau")]
    public int port = 8081;

    [Header("Scène")]
    public QuestCameraStreamer cameraStreamer;
    [Tooltip("Objet placé sur la feuille")]
    public Transform sheet;
    [Tooltip("Masquer la 3D si la feuille n'est plus vue depuis ce temps (s)")]
    public float hideAfter = 0.5f;
    [Tooltip("Lissage de la pose : 0 = aucun, 0.9 = très lissé (plus de retard)")]
    [Range(0f, 0.95f)] public float smoothing = 0.5f;

    [Tooltip("Image du jeu du PC, sur la feuille (créée sous Sheet/Content si vide)")]
    public ScreenMirrorView mirror;
    [Tooltip("Son du jeu joué par le casque (créé ici si vide)")]
    public HeadsetAudio sound;

    [Tooltip("Skybox du mode VR (chargée depuis Resources/ReVASkybox si vide)")]
    public Material vrSkybox;

    [Header("Manettes -> menu du PC")]
    [Tooltip("Envoyer les boutons des manettes au PC (navigation dans le menu)")]
    public bool sendControllerButtons = true;
    [Tooltip("Inclinaison du stick à partir de laquelle un mouvement compte (0..1)")]
    [Range(0.3f, 0.95f)] public float stickThreshold = 0.7f;

    [Header("Statut (optionnel)")]
    public TextMesh statusText;

    public int ReceivedPoses { get; private set; }

    struct PoseMsg { public int id; public bool found; public float[] r; public Vector3 t; }

    readonly object msgLock = new object();
    PoseMsg latest;
    bool hasNew;

    TcpListener listener;
    Thread thread;
    volatile bool running;
    volatile bool pcConnected;
    volatile NetworkStream pcStream;   // écriture des boutons (thread principal)
    volatile int vrRequest = -1;   // -1 : rien de nouveau, 0 : passthrough, 1 : skybox
    bool vrOn;
    float lastSeen = -999f;
    bool placed;

    void Start()
    {
        if (mirror == null && sheet != null)
        {
            var content = sheet.Find("Content");
            var go = new GameObject("Mirror");
            go.transform.SetParent(content != null ? content : sheet, false);
            mirror = go.AddComponent<ScreenMirrorView>();
        }
        if (sound == null) sound = gameObject.AddComponent<HeadsetAudio>();
        if (sheet != null) sheet.gameObject.SetActive(false);
        running = true;
        listener = new TcpListener(IPAddress.Any, port);
        listener.Start();
        thread = new Thread(ReceiveLoop) { IsBackground = true, Name = "ReVA-pose" };
        thread.Start();
        Debug.Log($"[ReVA] En attente du PC sur {NetworkInfo.LocalIPv4()}:{port}");
    }

    void ReceiveLoop()
    {
        while (running)
        {
            TcpClient client;
            try { client = listener.AcceptTcpClient(); }
            catch (Exception) { return; }

            pcConnected = true;
            Debug.Log($"[ReVA] PC connecté : {client.Client.RemoteEndPoint}");
            try
            {
                client.NoDelay = true;
                pcStream = client.GetStream();
                var reader = new MessageReader(pcStream);
                string line;
                while (running && (line = reader.ReadLine()) != null)
                {
                    var c = CultureInfo.InvariantCulture;
                    char kind = line.Length > 1 && line[1] == ' ' ? line[0] : '\0';
                    if (kind == 'T' || kind == 'A' || kind == 'W')
                    {
                        // En-tête texte puis contenu binaire : image du jeu (T) ou fichier son (A, W).
                        var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                        int sizeAt = kind == 'T' ? 5 : kind == 'A' ? 1 : 2;
                        if (p.Length <= sizeAt || !int.TryParse(p[sizeAt], NumberStyles.Integer, c, out int size) ||
                            size <= 0 || size > 64 * 1024 * 1024) break;
                        var data = new byte[size];
                        if (!reader.ReadExact(data)) break;
                        if (kind == 'T' && mirror != null && p.Length >= 6 &&
                            float.TryParse(p[3], NumberStyles.Float, c, out float w) &&
                            float.TryParse(p[4], NumberStyles.Float, c, out float h))
                            mirror.Post(data, w, h);
                        else if (kind == 'A' && sound != null && p.Length >= 3 &&
                                 float.TryParse(p[2], NumberStyles.Float, c, out float offset))
                            sound.PostMusic(data, offset);
                        else if (kind == 'W' && sound != null && int.TryParse(p[1], NumberStyles.Integer, c, out int index))
                            sound.PostSound(index, data);
                    }
                    else if (kind == 'C')
                    {
                        var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                        if (sound != null && p.Length >= 3 && double.TryParse(p[1], NumberStyles.Float, c, out double t))
                            sound.PostClock(t, p[2] == "1");
                    }
                    else if (kind == 'V')
                        vrRequest = line.Substring(2).Trim() == "1" ? 1 : 0;
                    else if (kind == 'S')
                    {
                        if (sound != null && int.TryParse(line.Substring(2).Trim(), NumberStyles.Integer, c, out int e))
                            sound.PostEvent(e);
                    }
                    else if (TryParse(line, out var msg))
                        lock (msgLock) { latest = msg; hasNew = true; }
                }
            }
            catch (Exception) { }
            finally
            {
                pcStream = null;
                client.Close();
                pcConnected = false;
                vrRequest = 0;  // PC parti : retour au passthrough
                Debug.Log("[ReVA] PC déconnecté");
            }
        }
    }

    static bool TryParse(string line, out PoseMsg msg)
    {
        msg = default;
        var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (p.Length < 3 || p[0] != "P") return false;
        var c = CultureInfo.InvariantCulture;
        if (!int.TryParse(p[1], NumberStyles.Integer, c, out msg.id)) return false;
        msg.found = p[2] == "1";
        if (!msg.found) return true;
        if (p.Length < 15) return false;
        msg.r = new float[9];
        for (int i = 0; i < 9; i++)
            if (!float.TryParse(p[3 + i], NumberStyles.Float, c, out msg.r[i])) return false;
        if (!float.TryParse(p[12], NumberStyles.Float, c, out float tx) ||
            !float.TryParse(p[13], NumberStyles.Float, c, out float ty) ||
            !float.TryParse(p[14], NumberStyles.Float, c, out float tz)) return false;
        msg.t = new Vector3(tx, ty, tz);
        return true;
    }

    void Update()
    {
        if (mirror != null) mirror.Pump();
        int vr = vrRequest;
        if (vr >= 0) { vrRequest = -1; SetVr(vr == 1); }
        PollControllers();

        PoseMsg msg = default;
        bool got;
        lock (msgLock) { got = hasNew; if (got) { msg = latest; hasNew = false; } }

        if (got)
        {
            ReceivedPoses++;
            statPoses++;
            if (!msg.found) statAbsent++;
            else if (cameraStreamer != null && cameraStreamer.TryGetCapturePose(msg.id, out var camPose))
            {
                ApplyPose(camPose, msg);
                statApplied++;
            }
            else statNoCamPose++;
        }
        LogStats();

        bool tracking = Time.time - lastSeen < hideAfter;
        if (sheet != null && sheet.gameObject.activeSelf != tracking)
        {
            sheet.gameObject.SetActive(tracking);
            if (!tracking) placed = false;
        }
        UpdateStatus(tracking);
    }

    // Manettes : un message par appui (front montant), stick avec hystérésis.
    readonly List<InputDevice> controllers = new List<InputDevice>();
    readonly HashSet<string> held = new HashSet<string>();

    void PollControllers()
    {
        var stream = pcStream;
        if (!sendControllerButtons || stream == null) { held.Clear(); return; }
        InputDevices.GetDevicesWithCharacteristics(InputDeviceCharacteristics.Controller, controllers);
        var down = new HashSet<string>();
        foreach (var d in controllers)
        {
            if (d.TryGetFeatureValue(CommonUsages.primary2DAxis, out Vector2 a))
            {
                // Hystérésis : il faut revenir sous la moitié du seuil pour relâcher.
                float t = stickThreshold;
                if (a.y > t || (a.y > t / 2 && held.Contains("U"))) down.Add("U");
                if (a.y < -t || (a.y < -t / 2 && held.Contains("D"))) down.Add("D");
                if (a.x < -t || (a.x < -t / 2 && held.Contains("L"))) down.Add("L");
                if (a.x > t || (a.x > t / 2 && held.Contains("R"))) down.Add("R");
            }
            if ((d.TryGetFeatureValue(CommonUsages.primaryButton, out bool p) && p) ||
                (d.TryGetFeatureValue(CommonUsages.triggerButton, out bool tr) && tr)) down.Add("E");
            if (d.TryGetFeatureValue(CommonUsages.secondaryButton, out bool s) && s) down.Add("B");
            if (d.TryGetFeatureValue(CommonUsages.menuButton, out bool m) && m) down.Add("M");
        }
        string msg = "";
        foreach (var k in down)
            if (!held.Contains(k)) msg += "K " + k + "\n";
        held.Clear();
        held.UnionWith(down);
        if (msg.Length == 0) return;
        try
        {
            var bytes = System.Text.Encoding.ASCII.GetBytes(msg);
            stream.Write(bytes, 0, bytes.Length);
        }
        catch (Exception) { }  // PC parti : la boucle de réception s'en occupe
    }

    // Diagnostic toutes les 2 s : adb logcat -s Unity | grep ReVA
    int statPoses, statApplied, statAbsent, statNoCamPose, statFrames, statMirror0;
    float statSince;

    void LogStats()
    {
        statFrames++;
        float el = Time.realtimeSinceStartup - statSince;
        if (el < 2f) return;
        int images = mirror != null ? mirror.ReceivedFrames - statMirror0 : 0;
        if (pcConnected)
            Debug.Log($"[ReVA] {el:0.0} s : {statPoses} poses ({statApplied} appliquées, {statAbsent} sans feuille, " +
                      $"{statNoCamPose} sans pose caméra), {images} images du jeu, {statFrames / el:0} img/s, " +
                      $"feuille {(sheet != null && sheet.gameObject.activeSelf ? "affichée" : "masquée")}");
        statPoses = statApplied = statAbsent = statNoCamPose = statFrames = 0;
        statMirror0 = mirror != null ? mirror.ReceivedFrames : 0;
        statSince = Time.realtimeSinceStartup;
    }

    void ApplyPose(Pose camPose, PoseMsg msg)
    {
        // OpenCV (Y vers le bas) -> Unity (Y vers le haut) : Ru = F R F, tu = F t, F = diag(1,-1,1)
        var r = msg.r;
        var col1 = new Vector3(-r[1], r[4], -r[7]);   // colonne Y de Ru
        var col2 = new Vector3(r[2], -r[5], r[8]);    // colonne Z de Ru
        var rotInCam = Quaternion.LookRotation(col2, col1);
        var posInCam = new Vector3(msg.t.x, -msg.t.y, msg.t.z);

        var pos = camPose.position + camPose.rotation * posInCam;
        var rot = camPose.rotation * rotInCam;

        if (sheet != null)
        {
            if (placed && smoothing > 0f)
            {
                float k = 1f - smoothing;
                pos = Vector3.Lerp(sheet.position, pos, k);
                rot = Quaternion.Slerp(sheet.rotation, rot, k);
            }
            sheet.SetPositionAndRotation(pos, rot);
            placed = true;
        }
        lastSeen = Time.time;
    }

    // Fond de la caméra : skybox opaque (VR) ou transparent (on voit le passthrough).
    void SetVr(bool on)
    {
        if (on == vrOn) return;
        var cam = Camera.main;
        if (cam == null) return;
        if (on)
        {
            if (vrSkybox == null) vrSkybox = Resources.Load<Material>("ReVASkybox");
            if (vrSkybox == null)
            {
                Debug.LogWarning("[ReVA] Mode VR : skybox absente (menu ReVA > Importer la skybox)");
                return;
            }
            RenderSettings.skybox = vrSkybox;
            cam.clearFlags = CameraClearFlags.Skybox;
        }
        else
        {
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = new Color(0f, 0f, 0f, 0f);
        }
        vrOn = on;
        Debug.Log($"[ReVA] Mode {(on ? "VR (skybox)" : "passthrough")}");
    }

    void UpdateStatus(bool tracking)
    {
        if (statusText == null) return;
        statusText.gameObject.SetActive(!tracking);
        if (tracking) return;

        string ip = NetworkInfo.LocalIPv4();
        string camLine = cameraStreamer == null ? "" :
            cameraStreamer.IsStreaming
                ? $"Caméra : http://{ip}:{cameraStreamer.port}/  ({cameraStreamer.ClientCount} client)\n"
                : "Caméra : non démarrée (permission ?)\n";
        string pcLine = !pcConnected ? $"En attente du PC sur {ip}:{port}"
                      : ReceivedPoses == 0 ? "PC connecté, en attente..."
                      : "PC connecté : feuille non détectée";
        statusText.text = camLine + pcLine;
    }

    void OnDestroy()
    {
        running = false;
        try { listener?.Stop(); } catch (Exception) { }
    }
}

// Lecture bufferisée d'un flux : lignes texte (\n) et blocs binaires de taille connue.
class MessageReader
{
    readonly Stream stream;
    readonly byte[] buf = new byte[64 * 1024];
    int pos, end;

    public MessageReader(Stream s) { stream = s; }

    bool Fill()
    {
        if (pos > 0 && pos == end) pos = end = 0;
        if (end == buf.Length)
        {
            if (pos == 0) return false;  // ligne trop longue
            Buffer.BlockCopy(buf, pos, buf, 0, end - pos);
            end -= pos;
            pos = 0;
        }
        int n = stream.Read(buf, end, buf.Length - end);
        if (n <= 0) return false;
        end += n;
        return true;
    }

    public string ReadLine()
    {
        int from = pos;
        while (true)
        {
            int nl = Array.IndexOf(buf, (byte)'\n', from, end - from);
            if (nl >= 0)
            {
                int len = nl - pos;
                if (len > 0 && buf[nl - 1] == (byte)'\r') len--;
                string line = System.Text.Encoding.ASCII.GetString(buf, pos, len);
                pos = nl + 1;
                return line;
            }
            int scanned = end - pos;  // déjà parcouru, relatif à pos (Fill peut décaler)
            if (!Fill()) return null;
            from = pos + scanned;
        }
    }

    public bool ReadExact(byte[] dst)
    {
        int done = 0;
        int k = Math.Min(end - pos, dst.Length);
        Buffer.BlockCopy(buf, pos, dst, 0, k);
        pos += k;
        done += k;
        while (done < dst.Length)
        {
            int n = stream.Read(dst, done, dst.Length - done);
            if (n <= 0) return false;
            done += n;
        }
        return true;
    }
}
