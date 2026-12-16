// Son du jeu joué par le casque : le PC envoie la musique de la map et les sons de frappe
// à la connexion, puis son horloge (~20 fois par seconde) et un message par frappe.
// La musique suit l'horloge du PC, celle qui juge les notes (voir src/net/headset.cpp) :
//   A <octets> <décalage s>\n<fichier>   W <i> <octets>\n<fichier>
//   C <temps musical s> <avance 0/1>     S <i>  (0 frappe, 1 frappe forte, 2 raté)

using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using UnityEngine;
using UnityEngine.Networking;

public class HeadsetAudio : MonoBehaviour
{
    [Tooltip("Décalage en plus (ms) : positif = musique jouée plus tôt")]
    public float extraOffsetMs = 80f;
    [Tooltip("Écart toléré avant de recaler la musique (s)")]
    public float resyncThreshold = 0.025f;

    readonly object inLock = new object();
    byte[] pendingMusic;
    float pendingOffset;
    readonly byte[][] pendingSfx = new byte[3][];
    readonly Queue<int> pendingEvents = new Queue<int>();
    double clockSong;
    bool clockRunning, clockValid;
    double clockReceivedAt;  // horloge locale à la réception (s)

    AudioSource music, sfx;
    AudioClip musicClip;
    readonly AudioClip[] sfxClips = new AudioClip[3];
    float musicOffset;
    float outputLatency;

    // ---------- Thread réseau ----------

    public void PostMusic(byte[] data, float offset)
    {
        lock (inLock) { pendingMusic = data; pendingOffset = offset; }
    }

    public void PostSound(int index, byte[] data)
    {
        if (index < 0 || index > 2) return;
        lock (inLock) pendingSfx[index] = data;
    }

    public void PostClock(double song, bool running)
    {
        // Horloge utilisable hors du thread principal (Time.* ne l'est pas).
        double now = NowSeconds();
        lock (inLock) { clockSong = song; clockRunning = running; clockReceivedAt = now; clockValid = true; }
    }

    public void PostEvent(int index)
    {
        lock (inLock) pendingEvents.Enqueue(index);
    }

    static readonly System.Diagnostics.Stopwatch watch = System.Diagnostics.Stopwatch.StartNew();
    static double NowSeconds() => watch.Elapsed.TotalSeconds;

    // ---------- Thread principal ----------

    void Awake()
    {
        music = gameObject.AddComponent<AudioSource>();
        music.playOnAwake = false;
        music.spatialBlend = 0f;
        sfx = gameObject.AddComponent<AudioSource>();
        sfx.playOnAwake = false;
        sfx.spatialBlend = 0f;

        // Sans AudioListener dans la scène, Unity ne joue aucun son (la caméra de la scène
        // est créée par script, elle n'en a pas forcément).
        if (FindAnyObjectByType<AudioListener>() == null)
        {
            var ears = Camera.main != null ? Camera.main.gameObject : gameObject;
            ears.AddComponent<AudioListener>();
            Debug.Log($"[ReVA] Son : AudioListener ajouté sur {ears.name}");
        }

        // Retard de la sortie audio : la musique est lancée d'autant plus tôt.
        AudioSettings.GetDSPBufferSize(out int length, out int count);
        int rate = AudioSettings.outputSampleRate > 0 ? AudioSettings.outputSampleRate : 48000;
        outputLatency = (float)length * Mathf.Max(1, count) / rate;
        Debug.Log($"[ReVA] Son : latence de sortie estimée {outputLatency * 1000f:0} ms");
    }

    void Update()
    {
        byte[] newMusic = null;
        float newOffset = 0f;
        var newSfx = new byte[3][];
        int[] events;
        double song, receivedAt;
        bool running, valid;
        lock (inLock)
        {
            if (pendingMusic != null) { newMusic = pendingMusic; newOffset = pendingOffset; pendingMusic = null; }
            for (int i = 0; i < 3; i++) { newSfx[i] = pendingSfx[i]; pendingSfx[i] = null; }
            events = pendingEvents.ToArray();
            pendingEvents.Clear();
            song = clockSong; running = clockRunning; receivedAt = clockReceivedAt; valid = clockValid;
        }

        if (newMusic != null)
        {
            musicOffset = newOffset;
            StartCoroutine(Load(newMusic, "musique", clip => { musicClip = clip; music.Stop(); music.clip = clip; }));
        }
        for (int i = 0; i < 3; i++)
        {
            int k = i;
            if (newSfx[i] != null) StartCoroutine(Load(newSfx[i], $"son{i}", clip => sfxClips[k] = clip));
        }
        foreach (int e in events)
            if (sfxClips[e] != null) sfx.PlayOneShot(sfxClips[e]);

        SyncMusic(song, running, valid, receivedAt);
    }

    void SyncMusic(double song, bool running, bool valid, double receivedAt)
    {
        if (musicClip == null || !valid) return;
        // Temps musical maintenant, + décalage de la map, + latence de sortie.
        double now = running ? song + (NowSeconds() - receivedAt) : song;
        double target = now + musicOffset + outputLatency + extraOffsetMs / 1000.0;

        if (!running || target < 0.0 || target >= musicClip.length)
        {
            if (music.isPlaying) music.Pause();
            return;
        }
        if (!music.isPlaying)
        {
            music.time = (float)target;
            music.Play();
        }
        else if (Math.Abs(music.time - target) > resyncThreshold)
        {
            music.time = (float)target;
        }
    }

    static AudioType Detect(byte[] d)
    {
        if (d.Length >= 4 && d[0] == 'R' && d[1] == 'I' && d[2] == 'F' && d[3] == 'F') return AudioType.WAV;
        if (d.Length >= 4 && d[0] == 'O' && d[1] == 'g' && d[2] == 'g' && d[3] == 'S') return AudioType.OGGVORBIS;
        return AudioType.MPEG;  // ID3 ou trame MP3
    }

    IEnumerator Load(byte[] data, string name, Action<AudioClip> done)
    {
        var type = Detect(data);
        string ext = type == AudioType.WAV ? "wav" : type == AudioType.OGGVORBIS ? "ogg" : "mp3";
        string path = Path.Combine(Application.temporaryCachePath, $"reva_{name}.{ext}");
        File.WriteAllBytes(path, data);
        using (var req = UnityWebRequestMultimedia.GetAudioClip("file://" + path, type))
        {
            ((DownloadHandlerAudioClip)req.downloadHandler).streamAudio = false;
            yield return req.SendWebRequest();
            if (req.result != UnityWebRequest.Result.Success)
            {
                Debug.LogError($"[ReVA] Son {name} illisible : {req.error}");
                yield break;
            }
            var clip = DownloadHandlerAudioClip.GetContent(req);
            Debug.Log($"[ReVA] Son {name} chargé ({clip.length:0.0} s)");
            done(clip);
        }
    }
}
