#include "ai/policy.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace reva {

  namespace {

    bool fail(std::string* error, const std::string& msg) {
      if (error) *error = msg;
      return false;
    }

    bool readU32(std::ifstream& in, uint32_t& v) {
      unsigned char b[4];
      if (!in.read(reinterpret_cast<char*>(b), 4)) return false;
      v = b[0] | (b[1] << 8) | (b[2] << 16) | (uint32_t(b[3]) << 24);
      return true;
    }

    bool readF32(std::ifstream& in, std::vector<float>& out, size_t n) {
      out.resize(n);
      for (size_t i = 0; i < n; ++i) {
        uint32_t u;
        if (!readU32(in, u)) return false;
        std::memcpy(&out[i], &u, 4);
      }
      return true;
    }

  }

  bool TiltPolicy::loadWeights(const std::string& path, std::string* error) {
    layers_.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in) return fail(error, "impossible d'ouvrir " + path);
    char magic[4];
    uint32_t version = 0, count = 0;
    if (!in.read(magic, 4) || std::memcmp(magic, "REVA", 4) != 0 || !readU32(in, version) ||
        version != 1 || !readU32(in, count) || count == 0 || count > 16)
      return fail(error, path + " : en-tete invalide");

    std::vector<Layer> layers(count);
    size_t widest = 0;
    for (Layer& l : layers) {
      uint32_t i = 0, o = 0;
      if (!readU32(in, i) || !readU32(in, o) || i == 0 || o == 0 || i > 4096 || o > 4096)
        return fail(error, path + " : couche invalide");
      l.in = int(i);
      l.out = int(o);
      if (!readF32(in, l.w, size_t(i) * o) || !readF32(in, l.b, o))
        return fail(error, path + " : fichier tronque");
      widest = std::max(widest, size_t(o));
    }
    if (layers.front().in != INPUTS || layers.back().out != 2)
      return fail(error, path + " : attendu " + std::to_string(INPUTS) + " entrees et 2 sorties");
    for (size_t k = 1; k < layers.size(); ++k)
      if (layers[k].in != layers[k - 1].out) return fail(error, path + " : couches incompatibles");

    layers_ = std::move(layers);
    bufA_.assign(widest, 0.0f);
    bufB_.assign(widest, 0.0f);
    return true;
  }

  bool TiltPolicy::load(const std::string& dir, std::string* error) {
    namespace fs = std::filesystem;
    const std::string jsonPath = (fs::path(dir) / "policy.json").string();
    std::ifstream in(jsonPath);
    if (!in) return fail(error, "impossible d'ouvrir " + jsonPath);
    nlohmann::json meta;
    try {
      in >> meta;
      if (meta.value("history", false))
        return fail(error, "modele avec historique de tilt : non pris en charge");
      const auto& n = meta.at("norm");
      norm_.tilt = n.at("tilt_scale").get<double>();
      norm_.dt = n.at("dt_scale").get<double>();
      norm_.hold = n.at("hold_scale").get<double>();
    } catch (const std::exception& e) {
      return fail(error, jsonPath + " : " + e.what());
    }
    if (!loadWeights((fs::path(dir) / "policy.bin").string(), error)) return false;

    // Même sortie qu'en Python pour le vecteur de contrôle : features et poids cohérents.
    if (meta.contains("check")) {
      const std::vector<float> x = meta["check"]["input"].get<std::vector<float>>();
      const std::vector<float> y = meta["check"]["output"].get<std::vector<float>>();
      float out[2];
      if (x.size() != size_t(INPUTS) || y.size() != 2) {
        layers_.clear();
        return fail(error, jsonPath + " : vecteur de controle invalide");
      }
      forward(x.data(), out);
      if (std::fabs(out[0] - y[0]) > 1e-3f || std::fabs(out[1] - y[1]) > 1e-3f) {
        layers_.clear();
        return fail(error, jsonPath + " : la sortie C++ differe de celle de PyTorch");
      }
    }
    return true;
  }

  void TiltPolicy::observe(const std::vector<Note>& notes, double songTime) {
    // Les notes ne passent que de non jugée à jugée, sauf après un redémarrage.
    if (cursor_ > int(notes.size()) || (cursor_ > 0 && !notes[cursor_ - 1].judged)) cursor_ = 0;
    while (cursor_ < int(notes.size()) && notes[cursor_].judged) ++cursor_;

    std::fill(input_.begin(), input_.end(), 0.0f);
    int k = 0;
    for (int i = cursor_; i < int(notes.size()) && k < LOOKAHEAD; ++i) {
      const Note& n = notes[i];
      if (n.judged) continue;
      float* f = &input_[size_t(k) * PER_NOTE];
      f[0] = 1.0f;
      f[1] = float((n.hitTime - songTime) / norm_.dt);
      if (n.dir >= 0 && n.dir < 4) f[2 + n.dir] = 1.0f;
      f[6] = float((n.isHold() ? n.endTime - n.hitTime : 0.0) / norm_.hold);
      ++k;
    }
  }

  void TiltPolicy::forward(const float* x, float* y) {
    const float* src = x;
    for (size_t k = 0; k < layers_.size(); ++k) {
      const Layer& l = layers_[k];
      const bool last = k + 1 == layers_.size();
      float* dst = last ? y : (src == bufA_.data() ? bufB_.data() : bufA_.data());
      for (int o = 0; o < l.out; ++o) {
        const float* w = &l.w[size_t(o) * l.in];
        float s = l.b[o];
        for (int i = 0; i < l.in; ++i) s += w[i] * src[i];
        dst[o] = last ? s : std::tanh(s);
      }
      src = dst;
    }
  }

  void TiltPolicy::act(double& rightDeg, double& upDeg) {
    if (!loaded()) {
      rightDeg = upDeg = 0.0;
      return;
    }
    float y[2];
    forward(input_.data(), y);
    rightDeg = y[0] * norm_.tilt;
    upDeg = y[1] * norm_.tilt;
  }

}
