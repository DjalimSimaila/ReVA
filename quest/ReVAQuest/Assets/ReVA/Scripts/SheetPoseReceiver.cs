// Reçoit la pose de la feuille calculée par le PC (src/headset.cpp, port 8081) et place
// l'objet "Sheet" dans le monde, par-dessus le passthrough.
//
// Message (une ligne) : P <frameId> <trouvée 0/1> <R 3x3, ligne par ligne> <t en m>
// Les autres lignes (M, N, J, G : état du jeu de rythme) vont à RhythmHeadsetView.
// R, t : repère feuille -> repère caméra, convention OpenCV (X droite, Y bas, Z devant).
//
// Repère de "Sheet" : X = grand côté de la feuille, Z = normale (vers la caméra), Y = -Y OpenCV.
// Son enfant "Content" est tourné pour que son +Y soit la normale de la feuille : on y pose
// la 3D comme sur un sol (X = grand côté, Y = haut, Z = petit côté).

using System;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Threading;
using UnityEngine;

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

    [Tooltip("Jeu de rythme affiché sur la feuille (créé sous Sheet/Content si vide)")]
    public RhythmHeadsetView rhythm;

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
    float lastSeen = -999f;
    bool placed;

    void Start()
    {
        if (rhythm == null && sheet != null)
        {
            var content = sheet.Find("Content");
            var go = new GameObject("Rhythm");
            go.transform.SetParent(content != null ? content : sheet, false);
            rhythm = go.AddComponent<RhythmHeadsetView>();
        }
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
                using var reader = new StreamReader(client.GetStream());
                string line;
                while (running && (line = reader.ReadLine()) != null)
                {
                    if (line.Length > 0 && line[0] != 'P') rhythm?.Post(line);
                    else if (TryParse(line, out var msg))
                        lock (msgLock) { latest = msg; hasNew = true; }
                }
            }
            catch (Exception) { }
            finally
            {
                client.Close();
                pcConnected = false;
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
        if (rhythm != null) rhythm.Pump();

        PoseMsg msg = default;
        bool got;
        lock (msgLock) { got = hasNew; if (got) { msg = latest; hasNew = false; } }

        if (got)
        {
            ReceivedPoses++;
            if (msg.found && cameraStreamer != null && cameraStreamer.TryGetCapturePose(msg.id, out var camPose))
                ApplyPose(camPose, msg);
        }

        bool tracking = Time.time - lastSeen < hideAfter;
        if (sheet != null && sheet.gameObject.activeSelf != tracking)
        {
            sheet.gameObject.SetActive(tracking);
            if (!tracking) placed = false;
        }
        UpdateStatus(tracking);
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
