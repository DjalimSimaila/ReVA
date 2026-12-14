#include "audio/audio.hpp"

#include <cmath>
#include <iostream>
#include <vector>

#if __has_include(<miniaudio/miniaudio.h>)
#include <miniaudio/miniaudio.h>
#define REVA_AUDIO 1
#elif __has_include(<miniaudio.h>)
#include <miniaudio.h>
#define REVA_AUDIO 1
#endif

namespace reva {

#ifdef REVA_AUDIO

  namespace {

    constexpr int RATE = 48000;
    constexpr double RESYNC_SEC = 0.025;  // écart musique/jeu toléré avant recalage

    void addNoiseBurst(std::vector<float>& pcm, size_t start, double dur, float gain) {
      unsigned state = 12345;
      const size_t n = (size_t)(dur * RATE);
      for (size_t i = 0; i < n && start + i < pcm.size(); ++i) {
        state = state * 1664525u + 1013904223u;
        const float noise = (float)((int)(state >> 16) - 32768) / 32768.f;
        pcm[start + i] += gain * noise * std::exp(-(float)i / (0.2f * n));
      }
    }

    void addKick(std::vector<float>& pcm, size_t start, float gain) {
      const size_t n = (size_t)(0.18 * RATE);
      double phase = 0.0;
      for (size_t i = 0; i < n && start + i < pcm.size(); ++i) {
        const double t = (double)i / RATE;
        phase += 2.0 * M_PI * (48.0 + 110.0 * std::exp(-t * 35.0)) / RATE;
        pcm[start + i] += gain * (float)(std::sin(phase) * std::exp(-t * 18.0));
      }
    }

  }

  struct AudioPlayer::Impl {
    ma_engine engine;
    bool ok = false;

    std::vector<float> pcm;
    ma_audio_buffer buffer;
    bool hasBuffer = false;
    ma_sound music;
    bool hasMusic = false;
    bool loop = false;

    ma_sound sounds[3];
    bool hasSound[3] = {false, false, false};

    void play(int i) {
      if (!ok || !hasSound[i]) return;
      ma_sound_seek_to_pcm_frame(&sounds[i], 0);
      ma_sound_start(&sounds[i]);
    }

    void dropMusic() {
      if (hasMusic) ma_sound_uninit(&music);
      if (hasBuffer) ma_audio_buffer_uninit(&buffer);
      hasMusic = hasBuffer = loop = false;
    }
  };

  AudioPlayer::AudioPlayer() : impl_(new Impl) {
    impl_->ok = ma_engine_init(nullptr, &impl_->engine) == MA_SUCCESS;
    if (!impl_->ok) {
      std::cerr << "Audio indisponible : le jeu continue sans son." << std::endl;
      return;
    }
    const char* files[3] = {"../assets/hitsounds/drum-hitnormal.wav",
                            "../assets/hitsounds/drum-hitclap.wav",
                            "../assets/hitsounds/combobreak.mp3"};
    for (int i = 0; i < 3; ++i) {
      impl_->hasSound[i] = ma_sound_init_from_file(&impl_->engine, files[i],
          MA_SOUND_FLAG_DECODE, nullptr, nullptr, &impl_->sounds[i]) == MA_SUCCESS;
      if (!impl_->hasSound[i]) std::cerr << "Son introuvable : " << files[i] << std::endl;
    }
  }

  AudioPlayer::~AudioPlayer() {
    if (!impl_->ok) return;
    impl_->dropMusic();
    for (int i = 0; i < 3; ++i)
      if (impl_->hasSound[i]) ma_sound_uninit(&impl_->sounds[i]);
    ma_engine_uninit(&impl_->engine);
  }

  bool AudioPlayer::loadMusic(const std::string& path) {
    if (!impl_->ok) return false;
    impl_->dropMusic();
    impl_->hasMusic = ma_sound_init_from_file(&impl_->engine, path.c_str(),
        MA_SOUND_FLAG_DECODE, nullptr, nullptr, &impl_->music) == MA_SUCCESS;
    if (!impl_->hasMusic) std::cerr << "Musique illisible : " << path << std::endl;
    return impl_->hasMusic;
  }

  bool AudioPlayer::useMetronome(double bpm) {
    if (!impl_->ok || bpm <= 0.0) return false;
    impl_->dropMusic();

    const size_t beat = (size_t)std::lround(60.0 / bpm * RATE);
    impl_->pcm.assign(beat * 4, 0.f);
    for (int i = 0; i < 4; ++i) {
      addKick(impl_->pcm, i * beat, i == 0 ? 0.6f : 0.4f);
      addNoiseBurst(impl_->pcm, i * beat + beat / 2, 0.04, 0.10f);
      if (i % 2 == 1) addNoiseBurst(impl_->pcm, i * beat, 0.10, 0.18f);
    }

    ma_audio_buffer_config cfg = ma_audio_buffer_config_init(
        ma_format_f32, 1, impl_->pcm.size(), impl_->pcm.data(), nullptr);
    cfg.sampleRate = RATE;
    if (ma_audio_buffer_init(&cfg, &impl_->buffer) != MA_SUCCESS) return false;
    impl_->hasBuffer = true;
    impl_->hasMusic = ma_sound_init_from_data_source(&impl_->engine, &impl_->buffer,
        0, nullptr, &impl_->music) == MA_SUCCESS;
    if (!impl_->hasMusic) return false;
    impl_->loop = true;
    ma_sound_set_looping(&impl_->music, MA_TRUE);
    return true;
  }

  void AudioPlayer::sync(double songTime, bool running) {
    if (!impl_->ok || !impl_->hasMusic) return;
    ma_sound& m = impl_->music;

    if (!running || songTime < 0.0) {
      if (ma_sound_is_playing(&m)) ma_sound_stop(&m);
      return;
    }

    float lengthSec = 0.f, cursorSec = 0.f;
    ma_sound_get_length_in_seconds(&m, &lengthSec);
    ma_sound_get_cursor_in_seconds(&m, &cursorSec);
    double want = songTime;
    if (impl_->loop && lengthSec > 0.f) want = std::fmod(want, lengthSec);
    else if (lengthSec > 0.f && want >= lengthSec) return;  // morceau fini

    double diff = want - cursorSec;
    if (impl_->loop && lengthSec > 0.f) diff = std::remainder(diff, (double)lengthSec);

    const bool playing = ma_sound_is_playing(&m);
    if (!playing || std::fabs(diff) > RESYNC_SEC) {
      ma_uint32 rate = RATE;
      ma_sound_get_data_format(&m, nullptr, nullptr, &rate, nullptr, 0);
      ma_sound_seek_to_pcm_frame(&m, (ma_uint64)(want * rate));
    }
    if (!playing) ma_sound_start(&m);
  }

  void AudioPlayer::playHit(bool strong) { impl_->play(strong ? 1 : 0); }
  void AudioPlayer::playMiss() { impl_->play(2); }

  void AudioPlayer::setVolume(float volume) {
    if (impl_->ok) ma_engine_set_volume(&impl_->engine, volume);
  }

#else

  struct AudioPlayer::Impl {};
  AudioPlayer::AudioPlayer() {
    std::cerr << "Compile sans miniaudio : pas de son." << std::endl;
  }
  AudioPlayer::~AudioPlayer() {}
  bool AudioPlayer::loadMusic(const std::string&) { return false; }
  bool AudioPlayer::useMetronome(double) { return false; }
  void AudioPlayer::sync(double, bool) {}
  void AudioPlayer::playHit(bool) {}
  void AudioPlayer::playMiss() {}
  void AudioPlayer::setVolume(float) {}

#endif

}
