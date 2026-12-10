// Environnements d'apprentissage par renforcement : N parties en parallèle, avec la
// logique EXACTE du jeu (RhythmGame + GameSession + TiltDetector::feed, comme reva_sim
// et le jeu réel), exposées en C pour Python (ctypes, tools/rl.py).
//
// Une étape = une image à `fps` (60 par défaut). Action : tilt (droite, haut) en degrés.
// Observation : TiltPolicy::observe (les 8 prochaines notes), identique à l'inférence.
// Récompense : par jugement (Perfect +1 ... Bad +1/6, Miss -1), tête et queue de hold.
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "ai/policy.hpp"
#include "game/game.hpp"
#include "game/session.hpp"
#include "pose/tilt.hpp"

namespace {

  using reva::GameSession;
  using reva::Note;
  using reva::RhythmGame;

  constexpr int kObs = reva::TiltPolicy::INPUTS;

  struct Env {
    std::vector<Note> notes;
    double approach = 1.5;
    std::unique_ptr<RhythmGame> game;
    std::unique_ptr<GameSession> session;
    reva::TiltDetector tilt;
    reva::TiltPolicy observer;  // sans poids : sert uniquement à construire l'observation
    double now = 0.0;
    bool done = true;
    int steps = 0;
    std::vector<reva::NoteEvent> lastEvents;
  };

  struct Batch {
    std::vector<Env> envs;
    double dt = 1.0 / 60.0;
  };

  float rewardFor(reva::Judgement j) {
    switch (j) {
      case reva::Perfect: return 1.0f;
      case reva::Great:   return 2.0f / 3.0f;
      case reva::Good:    return 1.0f / 3.0f;
      case reva::Bad:     return 1.0f / 6.0f;
      case reva::Miss:    return -1.0f;
    }
    return 0.0f;
  }

  void observe(Env& e, float* out) {
    if (!e.game) {
      std::memset(out, 0, sizeof(float) * kObs);
      return;
    }
    e.observer.observe(e.game->notes(), e.session->songTime(e.now));
    std::memcpy(out, e.observer.input().data(), sizeof(float) * kObs);
  }

}  // namespace

extern "C" {

  void* rl_create(int nEnvs, double fps) {
    auto* b = new Batch();
    b->envs.resize(nEnvs);
    b->dt = 1.0 / fps;
    return b;
  }

  void rl_destroy(void* h) { delete static_cast<Batch*>(h); }

  int rl_obs_size() { return kObs; }

  /// Nouvelle partie (mode Position) sur la map donnée. Écrit l'observation initiale.
  void rl_reset(void* h, int env, const double* t, const int* dir, const double* end, int n,
                double approach, float* obsOut) {
    Env& e = static_cast<Batch*>(h)->envs[env];
    e.notes.clear();
    for (int i = 0; i < n; ++i) {
      Note note{};
      note.hitTime = t[i];
      note.dir = dir[i];
      note.endTime = end[i] > t[i] ? end[i] : 0.0;
      note.judged = false;
      e.notes.push_back(note);
    }
    e.approach = approach;
    e.game = std::make_unique<RhythmGame>(e.notes, approach, RhythmGame::Position);
    e.session = std::make_unique<GameSession>(*e.game);
    e.tilt = reva::TiltDetector();
    e.now = 1000.0;  // origine arbitraire (horloge monotone)
    e.done = false;
    e.steps = 0;
    e.lastEvents.clear();
    // La session démarre comme en jeu : feuille vue, calibrée, lead-in de 2 s.
    e.session->onTracking(true, true, e.now);
    e.session->update(e.now);
    e.session->update(e.now);
    observe(e, obsOut);
  }

  /// Avance toutes les parties d'une image. actions : n*2 (droite, haut) en degrés.
  /// judg : n*5 compteurs de jugements de cette image (Perfect..Miss).
  void rl_step(void* h, const float* actions, float* obs, float* reward, uint8_t* done,
               int32_t* judg) {
    Batch& b = *static_cast<Batch*>(h);
    for (size_t i = 0; i < b.envs.size(); ++i) {
      Env& e = b.envs[i];
      reward[i] = 0.0f;
      done[i] = 0;
      std::memset(&judg[i * 5], 0, sizeof(int32_t) * 5);
      if (!e.game || e.done) {
        done[i] = 1;
        observe(e, &obs[i * kObs]);
        continue;
      }
      e.now += b.dt;
      ++e.steps;
      e.session->onTracking(true, true, e.now);
      double right = 0.0, up = 0.0;
      if (e.session->phase() == GameSession::Play) {
        right = actions[i * 2];
        up = actions[i * 2 + 1];
      }
      e.tilt.feed(right, up, e.now);
      for (const reva::TapEvent& t : e.tilt.takeTaps()) {
        if (t.press) e.session->tap(t.dir, t.time, 0.0, GameSession::Ai);
        else e.session->release(t.dir, t.time, 0.0, GameSession::Ai);
      }
      e.session->update(e.now);
      e.lastEvents = e.game->takeNoteEvents();
      for (const reva::NoteEvent& ev : e.lastEvents) {
        reward[i] += rewardFor(ev.judgement);
        ++judg[i * 5 + ev.judgement];
      }
      const GameSession::Phase p = e.session->phase();
      if (p == GameSession::Finished || p == GameSession::Failed) {
        done[i] = 1;
        e.done = true;
      }
      observe(e, &obs[i * kObs]);
    }
  }

  /// Observation courante d'une partie (sans avancer).
  void rl_observe(void* h, int env, float* obsOut) {
    observe(static_cast<Batch*>(h)->envs[env], obsOut);
  }

  /// info[16] : song_t, score, accuracy, hp, combo, max_combo, perfect, great, good, bad,
  /// miss, phase, active_dir, tilt_right, tilt_up, judged.
  void rl_info(void* h, int env, double* info) {
    Env& e = static_cast<Batch*>(h)->envs[env];
    if (!e.game) {
      std::memset(info, 0, sizeof(double) * 16);
      return;
    }
    info[0] = e.session->songTime(e.now);
    info[1] = e.game->score();
    info[2] = e.game->accuracy();
    info[3] = e.game->hp();
    info[4] = e.game->combo();
    info[5] = e.game->maxCombo();
    for (int j = 0; j < 5; ++j) info[6 + j] = e.game->count(static_cast<reva::Judgement>(j));
    info[11] = e.session->phase();
    info[12] = e.tilt.activeDir();
    info[13] = e.tilt.angleRight();
    info[14] = e.tilt.angleUp();
    info[15] = e.game->judgedCount();
  }

  /// Jugements de la dernière image : 5 doubles par événement (song_t, note, dir,
  /// jugement, queue). Retourne le nombre d'événements écrits (<= max).
  int rl_events(void* h, int env, double* out, int max) {
    Env& e = static_cast<Batch*>(h)->envs[env];
    int n = 0;
    for (const reva::NoteEvent& ev : e.lastEvents) {
      if (n >= max) break;
      out[n * 5 + 0] = ev.time;
      out[n * 5 + 1] = ev.note;
      out[n * 5 + 2] = ev.dir;
      out[n * 5 + 3] = ev.judgement;
      out[n * 5 + 4] = ev.tail ? 1 : 0;
      ++n;
    }
    return n;
  }

}
