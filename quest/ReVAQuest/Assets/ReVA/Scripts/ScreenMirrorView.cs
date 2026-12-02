// Affiche sur la feuille l'image du jeu dessinée par le PC (même rendu que sa fenêtre :
// skin, notes, jugements, score, HUD). Le PC l'envoie vue de dessus de la feuille
// (src/rendering/glCube.cpp, renderMirror), ~30 fois par seconde.
//
// Placé sous "Sheet/Content" : origine au centre de la feuille, X = droite, Z = haut de
// la feuille, Y = normale. L'image (PNG avec transparence) couvre une zone centrée sur
// la feuille (taille envoyée). Shader intégré Sprites/Default : toujours inclus dans le
// build et correct en stéréo (un shader maison s'affichait au centre de la vue, étiré).

using UnityEngine;

public class ScreenMirrorView : MonoBehaviour
{
    [Tooltip("Hauteur au-dessus du papier (m)")]
    public float lift = 0.002f;

    readonly object frameLock = new object();
    byte[] pending;
    float pendingW, pendingH;

    Texture2D tex;
    Transform quad;
    bool cleaned;

    public int ReceivedFrames { get; private set; }

    // Thread réseau (SheetPoseReceiver) : seule la dernière image compte.
    public void Post(byte[] png, float widthM, float heightM)
    {
        lock (frameLock) { pending = png; pendingW = widthM; pendingH = heightM; }
    }

    // Thread principal, appelé par SheetPoseReceiver.Update (même feuille masquée).
    public void Pump()
    {
        byte[] png;
        float w, h;
        lock (frameLock) { png = pending; w = pendingW; h = pendingH; pending = null; }
        if (png == null) return;

        if (quad == null) Build();
        if (!tex.LoadImage(png, false)) return;
        quad.localScale = new Vector3(w, 1f, h);
        quad.localPosition = Vector3.up * lift;
        ReceivedFrames++;

        // Le cube et le contour d'exemple de la scène laissent la place au jeu.
        if (!cleaned && transform.parent != null)
        {
            foreach (Transform t in transform.parent)
                if (t != transform && (t.name == "Cube" || t.name.StartsWith("Edge")))
                    t.gameObject.SetActive(false);
            cleaned = true;
        }
    }

    void Build()
    {
        tex = new Texture2D(2, 2, TextureFormat.RGBA32, false)
        {
            wrapMode = TextureWrapMode.Clamp,
            filterMode = FilterMode.Bilinear,
            name = "Jeu (PC)"
        };

        var mat = new Material(Shader.Find("Sprites/Default")) { mainTexture = tex };

        // Carré unité dans le plan de la feuille (X, Z), haut de l'image vers +Z.
        var mesh = new Mesh { name = "Miroir" };
        mesh.vertices = new[] {
            new Vector3(-0.5f, 0f, -0.5f), new Vector3(0.5f, 0f, -0.5f),
            new Vector3(0.5f, 0f, 0.5f), new Vector3(-0.5f, 0f, 0.5f) };
        mesh.uv = new[] { new Vector2(0f, 0f), new Vector2(1f, 0f), new Vector2(1f, 1f), new Vector2(0f, 1f) };
        mesh.triangles = new[] { 0, 2, 1, 0, 3, 2 };
        mesh.RecalculateBounds();

        var go = new GameObject("Image du jeu");
        go.transform.SetParent(transform, false);
        go.AddComponent<MeshFilter>().sharedMesh = mesh;
        go.AddComponent<MeshRenderer>().sharedMaterial = mat;
        quad = go.transform;
    }
}
