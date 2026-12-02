// Ajoute au manifest Android les permissions nécessaires à la Passthrough Camera API
// et au réseau, quel que soit le manifest généré par le SDK Meta.
#if UNITY_ANDROID
using System.IO;
using System.Xml;
using UnityEditor.Android;

public class ReVAManifestPermissions : IPostGenerateGradleAndroidProject
{
    public int callbackOrder => 999;

    static readonly string[] Permissions =
    {
        "android.permission.CAMERA",
        "horizonos.permission.HEADSET_CAMERA",
        "android.permission.INTERNET",
        "android.permission.ACCESS_NETWORK_STATE",
    };

    public void OnPostGenerateGradleAndroidProject(string path)
    {
        string manifestPath = Path.Combine(path, "src", "main", "AndroidManifest.xml");
        var doc = new XmlDocument();
        doc.Load(manifestPath);

        const string ns = "http://schemas.android.com/apk/res/android";
        var root = doc.DocumentElement;
        foreach (var perm in Permissions)
        {
            if (root.SelectSingleNode($"uses-permission[@*[local-name()='name']='{perm}']") != null) continue;
            var el = doc.CreateElement("uses-permission");
            el.SetAttribute("name", ns, perm);
            root.AppendChild(el);
        }
        doc.Save(manifestPath);
    }
}
#endif
