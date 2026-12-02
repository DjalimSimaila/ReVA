// Jeu de rythme dans le casque : recopie ce que le PC joue (src/game/headsetSync.cpp)
// et le dessine sur la feuille, par-dessus le passthrough.
//
// Placé sous "Sheet/Content" : origine au centre de la feuille, X = droite de la feuille,
// Z = haut de la feuille (repère écran du PC), Y = normale vers le joueur. En m.
//
// Messages (une ligne, reçus par SheetPoseReceiver sur la même connexion que les poses) :
//   M <n> <t> <dir> <fin> ...   la map (fin = 0 si note simple)
//   N <i> <état>                0 à venir, 1 tenue, 2 finie, 3 tenue mais relâchée
//   J <jugement> <dir>          0 Perfect, 1 Great, 2 Good, 3 Bad, 4 Miss
//   G <temps> <avance> <phase> <décompte> <approche> <large> <tilt> <dir tenue>
//     <largeur mm> <hauteur mm> <score> <combo> <pv> <précision>
//
// Comme sur le PC, chaque note part du bord du champ de vision, dans la direction de son
// côté, et glisse dans le plan de la feuille jusqu'au centre, atteint à l'instant exact.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Globalization;
using UnityEngine;

public class RhythmHeadsetView : MonoBehaviour
{
    [Header("Taille (m)")]
    public float noteSize = 0.045f;
    public float receptorSize = 0.06f;
    public float holdWidth = 0.028f;
    [Tooltip("Longueur maximale d'un couloir (feuille presque de profil)")]
    public float maxReach = 1.2f;
    [Tooltip("Marge du champ de vision où les notes apparaissent (0..0.4)")]
    [Range(0f, 0.4f)] public float viewMargin = 0.08f;

    [Header("Matériaux (créés si vides)")]
    public Material noteMaterial;   // Unlit/Color
    public Material lineMaterial;   // Sprites/Default (couleurs de sommets + alpha)

    // Couleur dominante des flèches Arrow-note/<dir>.png du PC.
    static readonly Color[] DirColor = {
        new Color(0.96f, 0.70f, 0.34f), new Color(0.31f, 0.80f, 0.89f),
        new Color(0.78f, 0.35f, 0.68f), new Color(0.78f, 0.35f, 0.68f) };
    static readonly string[] JudgementText = { "PERFECT", "GREAT", "GOOD", "BAD", "MISS" };
    static readonly Color[] JudgementColor = {
        new Color(0.55f, 0.95f, 1f), new Color(0.4f, 1f, 0.5f), new Color(1f, 0.9f, 0.35f),
        new Color(1f, 0.6f, 0.3f), new Color(1f, 0.25f, 0.25f) };

    struct NoteData { public double hit, end; public int dir, state; public Transform head, body; }

    readonly ConcurrentQueue<string> inbox = new ConcurrentQueue<string>();
    NoteData[] notes = new NoteData[0];

    // Dernier état "G"
    double pcSong;
    bool running;
    int phase, activeDir = -1, score, combo, hp = 100;
    float countdown, approach = 2.5f, tiltDeg, sheetW = 0.297f, sheetH = 0.210f, accuracy = 100f;
    bool wide = true, hasState;
    double clockOffset;
    bool clockValid;

    Material[] dirMats;
    Material grayMat, receptorMat, hpMat;
    readonly float[] reach = new float[4];
    LineRenderer[] rails;
    LineRenderer outline, burst;
    Transform receptor, hpBack, hpFront;
    TextMesh judgementText, hudText, phaseText;
    float judgementAt = -10f, burstAt = -10f;
    Font font;
    bool sceneCleaned;

    // ---------- Réception (thread réseau) ----------

    public void Post(string line) => inbox.Enqueue(line);

    // Appelé par SheetPoseReceiver.Update, même quand la feuille est masquée.
    public void Pump()
    {
        Init();
        while (inbox.TryDequeue(out var line))
        {
            try { Handle(line); }
            catch (Exception e) { Debug.LogWarning($"[ReVA] Message jeu illisible : {e.Message}"); }
        }
    }

    static float F(string s) => float.Parse(s, NumberStyles.Float, CultureInfo.InvariantCulture);
    static double D(string s) => double.Parse(s, NumberStyles.Float, CultureInfo.InvariantCulture);
    static int I(string s) => int.Parse(s, NumberStyles.Integer, CultureInfo.InvariantCulture);

    void Handle(string line)
    {
        var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (p.Length == 0) return;
        switch (p[0])
        {
            case "M":
                BuildNotes(p);
                break;
            case "N":
                if (p.Length >= 3)
                {
                    int i = I(p[1]);
                    if (i >= 0 && i < notes.Length) notes[i].state = I(p[2]);
                }
                break;
            case "J":
                if (p.Length >= 3) OnJudgement(I(p[1]), I(p[2]));
                break;
            case "G":
                if (p.Length >= 15) OnState(p);
                break;
        }
    }

    void OnState(string[] p)
    {
        pcSong = D(p[1]);
        bool nowRunning = p[2] == "1";
        phase = I(p[3]);
        countdown = F(p[4]);
        approach = Mathf.Max(0.3f, F(p[5]));
        wide = p[6] == "1";
        tiltDeg = F(p[7]);
        activeDir = I(p[8]);
        sheetW = F(p[9]) / 1000f;
        sheetH = F(p[10]) / 1000f;
        score = I(p[11]);
        combo = I(p[12]);
        hp = I(p[13]);
        accuracy = F(p[14]);
        hasState = true;

        // Horloge locale calée sur celle du PC : avance à chaque image, corrigée en douceur.
        double now = Time.realtimeSinceStartupAsDouble;
        double target = pcSong - now;
        if (!nowRunning || !running || !clockValid || Math.Abs(target - clockOffset) > 0.15)
            clockOffset = target;
        else
            clockOffset += (target - clockOffset) * 0.1;
        clockValid = true;
        running = nowRunning;
    }

    double SongTime() => running ? Time.realtimeSinceStartupAsDouble + clockOffset : pcSong;

    // ---------- Construction ----------

    // Pas Awake : ce composant peut être ajouté sous la feuille encore masquée, et Awake
    // n'arrive qu'à son affichage, alors que les messages arrivent avant.
    void Awake() => Init();

    void Init()
    {
        if (dirMats != null) return;
        font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
        if (noteMaterial == null) noteMaterial = new Material(Shader.Find("Unlit/Color"));
        if (lineMaterial == null) lineMaterial = new Material(Shader.Find("Sprites/Default"));

        dirMats = new Material[4];
        for (int d = 0; d < 4; d++) dirMats[d] = Tinted(DirColor[d]);
        grayMat = Tinted(new Color(0.45f, 0.45f, 0.45f));
        receptorMat = Tinted(new Color(0.85f, 0.85f, 0.85f));
        hpMat = Tinted(Color.green);

        rails = new LineRenderer[4];
        for (int d = 0; d < 4; d++)
        {
            rails[d] = MakeLine($"Rail {d}", 0.004f, false);
            rails[d].colorGradient = Fade(DirColor[d], 0.7f, 0.05f);
        }
        outline = MakeLine("Contour", 0.003f, true);
        outline.positionCount = 4;
        burst = MakeLine("Impact", 0.006f, true);
        burst.positionCount = 32;
        burst.enabled = false;

        receptor = MakeArrow("Receptacle", receptorMat).transform;
        receptor.localScale = Vector3.one * receptorSize;

        hpBack = MakeBox("PV fond", Tinted(new Color(0.1f, 0.1f, 0.1f))).transform;
        hpFront = MakeBox("PV", hpMat).transform;

        judgementText = MakeText("Jugement", 0.0045f);
        hudText = MakeText("Score", 0.0028f);
        phaseText = MakeText("Phase", 0.004f);
    }

    Material Tinted(Color c) => new Material(noteMaterial) { color = c };

    static Gradient Fade(Color c, float nearAlpha, float farAlpha)
    {
        var g = new Gradient();
        g.SetKeys(new[] { new GradientColorKey(c, 0f), new GradientColorKey(c, 1f) },
                  new[] { new GradientAlphaKey(nearAlpha, 0f), new GradientAlphaKey(farAlpha, 1f) });
        return g;
    }

    LineRenderer MakeLine(string name, float width, bool loop)
    {
        var go = new GameObject(name);
        go.transform.SetParent(transform, false);
        var lr = go.AddComponent<LineRenderer>();
        lr.useWorldSpace = false;
        lr.loop = loop;
        lr.widthMultiplier = width;
        lr.sharedMaterial = lineMaterial;
        lr.numCapVertices = 2;
        lr.alignment = LineAlignment.TransformZ;  // à plat dans la feuille
        go.transform.localRotation = Quaternion.Euler(90f, 0f, 0f);
        lr.positionCount = 2;
        return lr;
    }

    // Les LineRenderer sont tournés pour être à plat : leurs points sont donnés dans le
    // repère du GameObject tourné de 90° autour de X ((x, z) de la feuille -> (x, -z, 0)...).
    static Vector3 L(LineRenderer lr, Vector3 local) =>
        Quaternion.Inverse(lr.transform.localRotation) * local;

    GameObject MakeBox(string name, Material m)
    {
        var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
        go.name = name;
        Destroy(go.GetComponent<Collider>());
        go.transform.SetParent(transform, false);
        go.GetComponent<MeshRenderer>().sharedMaterial = m;
        return go;
    }

    TextMesh MakeText(string name, float size)
    {
        var go = new GameObject(name);
        go.transform.SetParent(transform, false);
        var tm = go.AddComponent<TextMesh>();
        tm.font = font;
        go.GetComponent<MeshRenderer>().sharedMaterial = font.material;
        tm.fontSize = 64;
        tm.characterSize = size;
        tm.anchor = TextAnchor.MiddleCenter;
        tm.alignment = TextAlignment.Center;
        tm.text = "";
        return tm;
    }

    // Flèche plate (pointe vers +Z), visible des deux côtés, taille unité.
    static Mesh arrowMesh;
    static Mesh ArrowMesh()
    {
        if (arrowMesh != null) return arrowMesh;
        var v = new List<Vector3> {
            new Vector3(0f, 0f, 0.5f), new Vector3(0.5f, 0f, 0f), new Vector3(-0.5f, 0f, 0f),
            new Vector3(0.2f, 0f, 0f), new Vector3(0.2f, 0f, -0.5f),
            new Vector3(-0.2f, 0f, -0.5f), new Vector3(-0.2f, 0f, 0f) };
        var one = new[] { 0, 1, 2, 3, 4, 5, 3, 5, 6 };
        var tris = new List<int>(one);
        for (int i = 0; i < one.Length; i += 3) tris.AddRange(new[] { one[i], one[i + 2], one[i + 1] });
        arrowMesh = new Mesh { name = "Fleche" };
        arrowMesh.SetVertices(v);
        arrowMesh.SetTriangles(tris, 0);
        arrowMesh.RecalculateNormals();
        arrowMesh.RecalculateBounds();
        return arrowMesh;
    }

    GameObject MakeArrow(string name, Material m)
    {
        var go = new GameObject(name);
        go.transform.SetParent(transform, false);
        go.AddComponent<MeshFilter>().sharedMesh = ArrowMesh();
        go.AddComponent<MeshRenderer>().sharedMaterial = m;
        return go;
    }

    // Rotation autour de la normale : la flèche pointe vers le côté de sa direction.
    static readonly float[] DirYaw = { 0f, 180f, -90f, 90f };

    void BuildNotes(string[] p)
    {
        foreach (var n in notes)
        {
            if (n.head != null) Destroy(n.head.gameObject);
            if (n.body != null) Destroy(n.body.gameObject);
        }
        int count = I(p[1]);
        notes = new NoteData[count];
        for (int i = 0; i < count && 4 + 3 * i < p.Length; i++)
        {
            var n = new NoteData { hit = D(p[2 + 3 * i]), dir = Mathf.Clamp(I(p[3 + 3 * i]), 0, 3) };
            n.end = D(p[4 + 3 * i]);
            var head = MakeArrow($"Note {i}", dirMats[n.dir]).transform;
            head.localRotation = Quaternion.Euler(0f, DirYaw[n.dir], 0f);
            head.localScale = Vector3.one * noteSize;
            head.gameObject.SetActive(false);
            n.head = head;
            if (n.end > n.hit)
            {
                n.body = MakeBox($"Tenue {i}", dirMats[n.dir]).transform;
                n.body.gameObject.SetActive(false);
            }
            notes[i] = n;
        }
        Debug.Log($"[ReVA] Map reçue : {count} notes");

        // La 3D d'exemple de la scène (cube, contour A4 fixe) laisse la place au jeu.
        if (!sceneCleaned && transform.parent != null)
        {
            foreach (Transform t in transform.parent)
                if (t != transform && (t.name == "Cube" || t.name.StartsWith("Edge")))
                    t.gameObject.SetActive(false);
            sceneCleaned = true;
        }
    }

    void OnJudgement(int j, int dir)
    {
        if (j < 0 || j > 4) return;
        judgementText.text = JudgementText[j];
        judgementText.color = JudgementColor[j];
        judgementAt = Time.time;
        if (j < 4 && dir >= 0 && dir < 4)
        {
            burst.colorGradient = Fade(DirColor[dir], 0.9f, 0.9f);
            burstAt = Time.time;
        }
    }

    // ---------- Rendu ----------

    static Vector3 Outward(int dir) =>
        dir == 0 ? Vector3.forward : dir == 1 ? Vector3.back : dir == 2 ? Vector3.left : Vector3.right;

    float Edge(int dir) => dir <= 1 ? sheetH * 0.5f : sheetW * 0.5f;

    // Distance où le couloir sort du champ de vision (repère de ce transform).
    float ViewReach(int dir, Camera cam)
    {
        float edge = Edge(dir);
        if (cam == null) return edge + 0.3f;
        var o = Outward(dir);
        for (float d = edge; d < maxReach; d += 0.01f)
        {
            var v = cam.WorldToViewportPoint(transform.TransformPoint(o * d));
            if (v.z <= 0f || v.x < viewMargin || v.x > 1f - viewMargin ||
                v.y < viewMargin || v.y > 1f - viewMargin)
                return d + noteSize * 0.6f;
        }
        return maxReach;
    }

    void Update()
    {
        Init();
        var cam = Camera.main;
        double song = SongTime();
        const float lift = 0.002f;  // juste au-dessus du papier

        // Couloirs : jusqu'au bord du champ de vision (lissés), ou courts.
        for (int d = 0; d < 4; d++)
        {
            float target = wide ? ViewReach(d, cam) : Edge(d) + 0.02f;
            reach[d] = reach[d] <= 0f || Mathf.Abs(target - reach[d]) > 0.3f
                ? target : Mathf.Lerp(reach[d], target, 0.1f);
            rails[d].enabled = wide && hasState;
            var o = Outward(d);
            rails[d].SetPosition(0, L(rails[d], o * Edge(d) + Vector3.up * lift));
            rails[d].SetPosition(1, L(rails[d], o * reach[d] + Vector3.up * lift));
        }

        // Contour de la vraie feuille (portrait ou paysage, comme le PC la voit).
        float hw = sheetW * 0.5f, hh = sheetH * 0.5f;
        outline.SetPosition(0, L(outline, new Vector3(-hw, lift, hh)));
        outline.SetPosition(1, L(outline, new Vector3(hw, lift, hh)));
        outline.SetPosition(2, L(outline, new Vector3(hw, lift, -hh)));
        outline.SetPosition(3, L(outline, new Vector3(-hw, lift, -hh)));
        outline.startColor = outline.endColor = new Color(1f, 1f, 1f, 0.5f);

        // Réceptacle : suit l'inclinaison ; coloré et grossi quand une direction est tenue.
        receptor.localPosition = Vector3.up * lift * 2f;
        if (activeDir >= 0 && activeDir < 4)
        {
            receptor.localRotation = Quaternion.Euler(0f, DirYaw[activeDir], 0f);
            receptor.localScale = Vector3.one * receptorSize * 1.25f;
            receptor.GetComponent<MeshRenderer>().sharedMaterial = dirMats[activeDir];
        }
        else
        {
            receptor.localRotation = Quaternion.Euler(0f, tiltDeg, 0f);
            receptor.localScale = Vector3.one * receptorSize;
            receptor.GetComponent<MeshRenderer>().sharedMaterial = receptorMat;
        }

        // Notes : arrivent au centre à l'instant exact, à vitesse constante par couloir.
        for (int i = 0; i < notes.Length; i++)
        {
            ref var n = ref notes[i];
            double remaining = (n.hit - song) / approach;
            bool holding = n.state == 1 || n.state == 3;
            if (holding) remaining = Math.Max(remaining, 0.0);
            bool show = hasState && n.state != 2 && remaining <= 1.0 && (holding || remaining >= -0.2);
            if (n.head.gameObject.activeSelf != show) n.head.gameObject.SetActive(show);
            if (n.body != null && !show && n.body.gameObject.activeSelf) n.body.gameObject.SetActive(false);
            if (!show) continue;

            var o = Outward(n.dir);
            float L0 = reach[n.dir];
            float headD = (float)remaining * L0;
            n.head.localPosition = o * headD + Vector3.up * lift * 3f;

            if (n.body != null)
            {
                float tailD = (float)Math.Min(1.0, Math.Max(remaining, (n.end - song) / approach)) * L0;
                float len = tailD - headD;
                bool bodyShown = len > 0.001f;
                if (n.body.gameObject.activeSelf != bodyShown) n.body.gameObject.SetActive(bodyShown);
                if (bodyShown)
                {
                    n.body.localPosition = o * (headD + len * 0.5f) + Vector3.up * lift * 2.5f;
                    n.body.localRotation = Quaternion.Euler(0f, DirYaw[n.dir], 0f);
                    n.body.localScale = new Vector3(holdWidth, 0.001f, len);
                    n.body.GetComponent<MeshRenderer>().sharedMaterial = n.state == 3 ? grayMat : dirMats[n.dir];
                }
            }
        }

        // Impact : anneau qui s'élargit et s'efface.
        float tb = Time.time - burstAt;
        burst.enabled = tb < 0.3f;
        if (burst.enabled)
        {
            float r = Mathf.Lerp(receptorSize * 0.5f, receptorSize * 2.2f, tb / 0.3f);
            for (int k = 0; k < 32; k++)
            {
                float a = k * Mathf.PI * 2f / 32f;
                burst.SetPosition(k, L(burst, new Vector3(Mathf.Cos(a) * r, lift * 4f, Mathf.Sin(a) * r)));
            }
            burst.widthMultiplier = Mathf.Lerp(0.008f, 0.001f, tb / 0.3f);
        }

        // Jugement : apparaît en grand puis s'efface, au-dessus du centre.
        float tj = Time.time - judgementAt;
        judgementText.gameObject.SetActive(tj < 0.45f);
        if (tj < 0.45f)
        {
            judgementText.transform.localPosition = Vector3.up * (0.05f + tj * 0.04f);
            float pop = tj < 0.08f ? Mathf.Lerp(1.4f, 1f, tj / 0.08f) : 1f;
            judgementText.transform.localScale = Vector3.one * pop;
            var c = judgementText.color;
            c.a = tj < 0.3f ? 1f : 1f - (tj - 0.3f) / 0.15f;
            judgementText.color = c;
        }

        // Score / combo au-dessus du bord haut, PV le long de ce bord.
        hudText.gameObject.SetActive(hasState);
        hudText.transform.localPosition = new Vector3(0f, 0.03f, hh + 0.02f);
        hudText.text = combo >= 2 ? $"{score}   x{combo}   {accuracy:0.0}%" : $"{score}   {accuracy:0.0}%";
        float ratio = Mathf.Clamp01(hp / 100f);
        float barW = sheetW * 0.67f;
        hpBack.localPosition = new Vector3(0f, lift, hh + 0.008f);
        hpBack.localScale = new Vector3(barW, 0.001f, 0.006f);
        hpFront.localPosition = new Vector3(-barW * 0.5f + barW * ratio * 0.5f, lift * 2f, hh + 0.008f);
        hpFront.localScale = new Vector3(Mathf.Max(0.0001f, barW * ratio), 0.0012f, 0.006f);
        hpMat.color = Color.Lerp(new Color(0.9f, 0.15f, 0.15f), new Color(0.15f, 0.85f, 0.2f), ratio);

        // Phase de la partie (même textes que le PC).
        phaseText.text = PhaseText();
        phaseText.gameObject.SetActive(phaseText.text.Length > 0);
        phaseText.transform.localPosition = new Vector3(0f, 0.09f, 0f);

        // Les textes regardent le joueur.
        if (cam != null)
            foreach (var t in new[] { judgementText.transform, hudText.transform, phaseText.transform })
                t.rotation = Quaternion.LookRotation(t.position - cam.transform.position, cam.transform.up);
    }

    string PhaseText()
    {
        if (!hasState) return "";
        switch (phase)
        {
            case 0: return "Montre la feuille a la camera";
            case 1: return "Tiens la feuille immobile";
            case 2: return countdown > 0f ? ((int)(countdown * 2f) + 1).ToString() : "";
            case 3: return "PAUSE";
            case 4: return "Feuille perdue";
            case 5: return $"TERMINE\nScore {score}  Precision {accuracy:0.0}%";
            case 6: return $"ECHEC\nScore {score}";
            default: return "";
        }
    }
}
