// Configuration automatique du projet pour le Quest 3 et build de l'APK.
// Menu ReVA dans l'éditeur, ou en ligne de commande (voir quest/build.sh) :
//   Unity -batchmode -buildTarget Android -executeMethod ReVAProjectSetup.Configure -quit
//   Unity -batchmode -buildTarget Android -executeMethod ReVAProjectSetup.Build

using System.IO;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using UnityEditor.XR.Management;
using UnityEditor.XR.Management.Metadata;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.XR;
using UnityEngine.Rendering;
using UnityEngine.XR.Management;
using UnityEngine.XR.OpenXR;
using UnityEngine.XR.OpenXR.Features.Interactions;
using UnityEngine.XR.OpenXR.Features.MetaQuestSupport;
using UnityEngine.XR.ARFoundation;
using MetaSession = UnityEngine.XR.OpenXR.Features.Meta.ARSessionFeature;
using MetaCamera = UnityEngine.XR.OpenXR.Features.Meta.ARCameraFeature;

public static class ReVAProjectSetup
{
    const string ScenePath = "Assets/Scenes/ReVA.unity";
    const string MaterialDir = "Assets/ReVA/Materials";
    const string ApkPath = "Builds/ReVA.apk";
    // Skybox du mode VR : copie de assets/skybox.png (croix 4x3) importée en cubemap.
    // Dans Resources : chargée par SheetPoseReceiver, sans dépendre de la scène.
    const string SkyboxSource = "../../../assets/skybox.png";  // depuis Assets/
    const string SkyboxTexture = "Assets/ReVA/Resources/ReVASkybox.png";
    const string SkyboxMaterial = "Assets/ReVA/Resources/ReVASkybox.mat";

    // Feuille A4 (m), comme a4ObjectPoints() côté PC
    const float SheetW = 0.297f, SheetH = 0.210f;

    [MenuItem("ReVA/1. Configurer le projet (Quest 3)")]
    public static void Configure()
    {
        ConfigurePlayer();
        ConfigureXR();
        ImportSkybox();
        CreateScene();
        AssetDatabase.SaveAssets();
        Debug.Log("[ReVA] Projet configuré");
    }

    [MenuItem("ReVA/2. Construire l'APK")]
    public static void Build()
    {
        ImportSkybox();  // aussi avec "build.sh build", qui ne reconfigure pas
        EditorUserBuildSettings.buildAppBundle = false;
        Directory.CreateDirectory(Path.GetDirectoryName(ApkPath));
        var report = BuildPipeline.BuildPlayer(new BuildPlayerOptions
        {
            scenes = new[] { ScenePath },
            locationPathName = ApkPath,
            target = BuildTarget.Android,
            targetGroup = BuildTargetGroup.Android,
            options = BuildOptions.None,
        });
        var s = report.summary;
        Debug.Log($"[ReVA] Build {s.result} : {s.outputPath} ({s.totalSize / (1024 * 1024)} Mo, {s.totalErrors} erreur(s))");
        if (Application.isBatchMode) EditorApplication.Exit(s.result == BuildResult.Succeeded ? 0 : 1);
    }

    [MenuItem("ReVA/3. Importer la skybox (mode VR)")]
    public static void ImportSkybox()
    {
        string src = Path.GetFullPath(Path.Combine(Application.dataPath, SkyboxSource));
        if (!File.Exists(src))
        {
            Debug.LogWarning($"[ReVA] Skybox introuvable : {src} (mode VR indisponible)");
            return;
        }
        Directory.CreateDirectory(Path.GetDirectoryName(SkyboxTexture));
        File.Copy(src, SkyboxTexture, true);
        AssetDatabase.ImportAsset(SkyboxTexture, ImportAssetOptions.ForceUpdate);

        var importer = (TextureImporter)AssetImporter.GetAtPath(SkyboxTexture);
        importer.textureShape = TextureImporterShape.TextureCube;
        importer.generateCubemap = TextureImporterGenerateCubemap.FullCubemap;  // croix 4x3
        importer.sRGBTexture = true;
        importer.SaveAndReimport();

        var cubemap = AssetDatabase.LoadAssetAtPath<Cubemap>(SkyboxTexture);
        var mat = AssetDatabase.LoadAssetAtPath<Material>(SkyboxMaterial);
        if (mat == null)
        {
            mat = new Material(Shader.Find("Skybox/Cubemap"));
            AssetDatabase.CreateAsset(mat, SkyboxMaterial);
        }
        mat.SetTexture("_Tex", cubemap);
        EditorUtility.SetDirty(mat);
        AssetDatabase.SaveAssets();
        Debug.Log($"[ReVA] Skybox importée : {SkyboxMaterial}");
    }

    static void ConfigurePlayer()
    {
        var android = NamedBuildTarget.Android;
        PlayerSettings.companyName = "ReVA";
        PlayerSettings.productName = "ReVA";
        PlayerSettings.SetApplicationIdentifier(android, "fr.reva.quest");
        PlayerSettings.SetScriptingBackend(android, ScriptingImplementation.IL2CPP);
        PlayerSettings.Android.targetArchitectures = AndroidArchitecture.ARM64;
        PlayerSettings.Android.minSdkVersion = AndroidSdkVersions.AndroidApiLevel32;
        PlayerSettings.colorSpace = ColorSpace.Linear;
        PlayerSettings.SetUseDefaultGraphicsAPIs(BuildTarget.Android, false);
        PlayerSettings.SetGraphicsAPIs(BuildTarget.Android, new[] { GraphicsDeviceType.Vulkan });
        PlayerSettings.defaultInterfaceOrientation = UIOrientation.LandscapeLeft;
        EditorUserBuildSettings.androidBuildSubtarget = MobileTextureSubtarget.ASTC;

        // OpenXR utilise l'Input System : "Both" garde aussi l'ancien système
        var ps = new SerializedObject(Unsupported.GetSerializedAssetInterfaceSingleton("PlayerSettings"));
        var input = ps.FindProperty("activeInputHandler");
        if (input != null) { input.intValue = 2; ps.ApplyModifiedProperties(); }
    }

    static void ConfigureXR()
    {
        if (!EditorBuildSettings.TryGetConfigObject(XRGeneralSettings.settingsKey,
                out XRGeneralSettingsPerBuildTarget perTarget) || perTarget == null)
        {
            Directory.CreateDirectory("Assets/XR");
            perTarget = ScriptableObject.CreateInstance<XRGeneralSettingsPerBuildTarget>();
            AssetDatabase.CreateAsset(perTarget, "Assets/XR/XRGeneralSettingsPerBuildTarget.asset");
            EditorBuildSettings.AddConfigObject(XRGeneralSettings.settingsKey, perTarget, true);
        }
        if (!perTarget.HasSettingsForBuildTarget(BuildTargetGroup.Android))
            perTarget.CreateDefaultSettingsForBuildTarget(BuildTargetGroup.Android);
        if (!perTarget.HasManagerSettingsForBuildTarget(BuildTargetGroup.Android))
            perTarget.CreateDefaultManagerSettingsForBuildTarget(BuildTargetGroup.Android);

        var general = perTarget.SettingsForBuildTarget(BuildTargetGroup.Android);
        general.InitManagerOnStart = true;
        XRPackageMetadataStore.AssignLoader(general.Manager, typeof(OpenXRLoader).FullName, BuildTargetGroup.Android);

        var openxr = OpenXRSettings.GetSettingsForBuildTargetGroup(BuildTargetGroup.Android);
        openxr.renderMode = OpenXRSettings.RenderMode.SinglePassInstanced;
        openxr.GetFeature<MetaQuestFeature>().enabled = true;
        openxr.GetFeature<OculusTouchControllerProfile>().enabled = true;
        // Passthrough : session AR + caméra Meta (sans "Camera Image Support" :
        // les images partent au PC via WebCamTexture, voir QuestCameraStreamer)
        openxr.GetFeature<MetaSession>().enabled = true;
        openxr.GetFeature<MetaCamera>().enabled = true;
        // Le passthrough Meta est une couche de composition : sans cette feature,
        // la couche n'est jamais créée et le fond reste noir
        openxr.GetFeature<UnityEngine.XR.OpenXR.Features.CompositionLayers.OpenXRCompositionLayersFeature>().enabled = true;
        EditorUtility.SetDirty(openxr);
    }

    static Material MakeMaterial(string name, string shader, Color color)
    {
        Directory.CreateDirectory(MaterialDir);
        string path = $"{MaterialDir}/{name}.mat";
        var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
        if (mat == null)
        {
            mat = new Material(Shader.Find(shader));
            AssetDatabase.CreateAsset(mat, path);
        }
        mat.color = color;
        EditorUtility.SetDirty(mat);
        return mat;
    }

    static GameObject Box(string name, Transform parent, Vector3 pos, Vector3 size, Material mat)
    {
        var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
        go.name = name;
        Object.DestroyImmediate(go.GetComponent<Collider>());
        go.transform.SetParent(parent, false);
        go.transform.localPosition = pos;
        go.transform.localScale = size;
        go.GetComponent<MeshRenderer>().sharedMaterial = mat;
        return go;
    }

    static void CreateScene()
    {
        Directory.CreateDirectory(Path.GetDirectoryName(ScenePath));
        var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        // Session AR (passthrough)
        new GameObject("AR Session").AddComponent<ARSession>();

        // Caméra suivie par le casque, fond transparent = on voit le passthrough
        var camGo = new GameObject("Main Camera") { tag = "MainCamera" };
        var cam = camGo.AddComponent<Camera>();
        cam.clearFlags = CameraClearFlags.SolidColor;
        cam.backgroundColor = new Color(0f, 0f, 0f, 0f);
        cam.nearClipPlane = 0.05f;
        var tpd = camGo.AddComponent<TrackedPoseDriver>();
        tpd.positionInput = new InputActionProperty(
            new InputAction("Position", binding: "<XRHMD>/centerEyePosition", expectedControlType: "Vector3"));
        tpd.rotationInput = new InputActionProperty(
            new InputAction("Rotation", binding: "<XRHMD>/centerEyeRotation", expectedControlType: "Quaternion"));
        camGo.AddComponent<ARCameraManager>();
        camGo.AddComponent<AudioListener>();  // sans lui, aucun son n'est joué

        var lightGo = new GameObject("Directional Light");
        var light = lightGo.AddComponent<Light>();
        light.type = LightType.Directional;
        lightGo.transform.rotation = Quaternion.Euler(50f, -30f, 0f);

        // Texte de statut (IP, connexions), visible tant que la feuille n'est pas suivie
        var textGo = new GameObject("Status");
        textGo.transform.SetParent(camGo.transform, false);
        textGo.transform.localPosition = new Vector3(0f, 0f, 1.5f);
        var tm = textGo.AddComponent<TextMesh>();
        tm.font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
        textGo.GetComponent<MeshRenderer>().sharedMaterial = tm.font.material;
        tm.fontSize = 60;
        tm.characterSize = 0.01f;
        tm.anchor = TextAnchor.MiddleCenter;
        tm.alignment = TextAlignment.Center;
        tm.color = Color.white;
        tm.text = "ReVA";

        // Feuille : "Sheet" reçoit la pose du PC, la 3D va sous "Content" (Y = normale)
        var sheet = new GameObject("Sheet").transform;
        var content = new GameObject("Content").transform;
        content.SetParent(sheet, false);
        content.localRotation = Quaternion.Euler(90f, 0f, 0f);

        var cubeMat = MakeMaterial("Cube", "Standard", new Color(0.2f, 0.5f, 1f));
        var edgeMat = MakeMaterial("SheetOutline", "Unlit/Color", new Color(1f, 0.85f, 0f));
        // Cube et contour : affichés jusqu'à ce que le PC envoie la map du jeu.
        Box("Cube", content, new Vector3(0f, 0.05f, 0f), Vector3.one * 0.1f, cubeMat);
        // Contour de la feuille : sert à juger l'alignement avec la vraie feuille
        const float e = 0.004f;
        Box("Edge +Z", content, new Vector3(0f, 0.001f, SheetH / 2), new Vector3(SheetW, e / 2, e), edgeMat);
        Box("Edge -Z", content, new Vector3(0f, 0.001f, -SheetH / 2), new Vector3(SheetW, e / 2, e), edgeMat);
        Box("Edge +X", content, new Vector3(SheetW / 2, 0.001f, 0f), new Vector3(e, e / 2, SheetH), edgeMat);
        Box("Edge -X", content, new Vector3(-SheetW / 2, 0.001f, 0f), new Vector3(e, e / 2, SheetH), edgeMat);

        // Image du jeu envoyée par le PC (voir ScreenMirrorView)
        var mirrorGo = new GameObject("Mirror");
        mirrorGo.transform.SetParent(content, false);
        var mirror = mirrorGo.AddComponent<ScreenMirrorView>();

        var reva = new GameObject("ReVA");
        var streamer = reva.AddComponent<QuestCameraStreamer>();
        streamer.head = camGo.transform;
        var receiver = reva.AddComponent<SheetPoseReceiver>();
        receiver.cameraStreamer = streamer;
        receiver.sheet = sheet;
        receiver.statusText = tm;
        receiver.mirror = mirror;

        EditorSceneManager.SaveScene(scene, ScenePath);
        EditorBuildSettings.scenes = new[] { new EditorBuildSettingsScene(ScenePath, true) };
    }
}
