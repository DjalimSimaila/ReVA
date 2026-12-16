#include <GL/glew.h>     
#include <GLFW/glfw3.h>  

#include <glm/glm.hpp>           
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>  

#include "cv_compat.hpp"
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include "game/game.hpp"
#include "config.hpp"
#include "game/lanes.hpp"
#include "rendering/renderer.hpp"
#include "pose/tilt.hpp"

namespace {
// Dimensions courantes de la feuille en mm (paysage 297x210, portrait 210x297).
// Mises à jour par glCubeSetGame à partir de l'orientation déduite par estimatePose.
float sheetW_ = 297.f, sheetH_ = 210.f;
const glm::vec3 SHEET_COLOR(1.f, 1.f, 1.f);           
const glm::vec3 BACKGROUND(0.25f, 0.25f, 0.3f);        
const glm::vec3 TILT_PLANE_COLOR(0.35f, 0.65f, 0.75f);

const char* vertexSrc = R"(
#version 330 core
layout(location = 0) in vec3 aPos;  
uniform mat4 uMVP;                 
void main() {
  gl_Position = uMVP * vec4(aPos, 1.0);
}
)";

const char* fragmentSrc = R"(
#version 330 core
uniform vec3 uColor;
uniform float uAlpha;
out vec4 FragColor;
void main() {
  FragColor = vec4(uColor, uAlpha);
}
)";

// Shaders du fond caméra : quad plein écran en clip-space direct (-1..1).
const char* bgVertexSrc = R"(
#version 330 core
layout(location = 0) in vec2 aPos;  // position du quad en clip-space
out vec2 vUV;
void main() {
  vUV = aPos * 0.5 + 0.5;           // -1..1 -> 0..1
  gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

const char* bgFragmentSrc = R"(
#version 330 core
in vec2 vUV;
uniform sampler2D uTexture;
out vec4 FragColor;
void main() {
  FragColor = texture(uTexture, vUV);
}
)";

// Mode VR (touche B) : skybox en fond à la place de l'image caméra. La texture est une
// croix horizontale 4x3 (assets/skybox.png) : rangée du milieu = gauche, avant, droite,
// arrière ; haut au-dessus de l'avant, bas en dessous. Chaque pixel de l'écran est
// ramené à un rayon de la caméra (inverse de la projection tirée de K), puis à une face.
const char* skyVertexSrc = R"(
#version 330 core
layout(location = 0) in vec2 aPos;
out vec2 vNdc;
void main() {
  vNdc = aPos;
  gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

const char* skyFragmentSrc = R"(
#version 330 core
in vec2 vNdc;
uniform sampler2D uTexture;
uniform mat4 uInvProj;   // clip -> repère caméra OpenCV (x droite, y bas, z devant)
uniform float uInset;    // demi-texel d'une face : pas de fuite entre faces voisines
out vec4 FragColor;
void main() {
  vec4 p = uInvProj * vec4(vNdc, 0.0, 1.0);
  vec3 c = p.xyz / p.w;
  vec3 d = vec3(c.x, -c.y, c.z);   // repère du ciel : x droite, y haut, z devant
  vec3 a = abs(d);
  vec2 uv, cell;                   // cell : colonne, rangée (depuis le bas) de la croix
  if (a.x >= a.y && a.x >= a.z) {
    if (d.x > 0.0) { uv = vec2(-d.z, d.y) / a.x; cell = vec2(2.0, 1.0); }  // droite
    else           { uv = vec2( d.z, d.y) / a.x; cell = vec2(0.0, 1.0); }  // gauche
  } else if (a.y >= a.z) {
    if (d.y > 0.0) { uv = vec2(d.x, -d.z) / a.y; cell = vec2(1.0, 2.0); }  // haut
    else           { uv = vec2(d.x,  d.z) / a.y; cell = vec2(1.0, 0.0); }  // bas
  } else {
    if (d.z > 0.0) { uv = vec2( d.x, d.y) / a.z; cell = vec2(1.0, 1.0); }  // avant
    else           { uv = vec2(-d.x, d.y) / a.z; cell = vec2(3.0, 1.0); }  // arrière
  }
  uv = clamp(uv * 0.5 + 0.5, uInset, 1.0 - uInset);
  FragColor = vec4(texture(uTexture, (cell + uv) / vec2(4.0, 3.0)).rgb, 1.0);
}
)";

// Deux triangles formant un quad plein écran.
const float BG_QUAD[] = {
    -1.f, -1.f,  1.f, -1.f,  1.f, 1.f,
    -1.f, -1.f,  1.f,  1.f, -1.f, 1.f,
};

// Shaders "sprite" : quad unité texturé, transformé par uMVP (repère de la feuille).
const char* spriteVertexSrc = R"(
#version 330 core
layout(location = 0) in vec2 aPos;  // quad unité centré, -0.5..0.5
uniform mat4 uMVP;
out vec2 vUV;
void main() {
  vUV = aPos + 0.5;                 // 0..1
  gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
)";

const char* spriteFragmentSrc = R"(
#version 330 core
in vec2 vUV;
uniform sampler2D uTexture;
uniform vec3 uTint;
uniform float uAlpha;
out vec4 FragColor;
void main() {
  FragColor = texture(uTexture, vUV) * vec4(uTint, uAlpha);
}
)";

const float SPRITE_QUAD[] = {
    -0.5f, -0.5f,  0.5f, -0.5f,  0.5f, 0.5f,
    -0.5f, -0.5f,  0.5f,  0.5f, -0.5f, 0.5f,
};


GLFWwindow* window = nullptr;
GLuint program = 0;           
GLint mvpLoc = -1, colorLoc = -1, alphaLoc = -1;
GLuint vao = 0, vbo = 0;     
GLuint ebo = 0;               
glm::mat4 proj(1.f);           
glm::mat4 lastModelView(1.f); 
bool hasPose = false;          

// Plan de référence du tilt + axes de la feuille (touche T).
GLuint axisVao = 0, axisVbo = 0;
bool tiltPlaneEnabled = true;

// Ressources du passthrough (fond caméra).
GLuint bgProgram = 0, bgVao = 0, bgVbo = 0, bgTexture = 0;
GLint bgTextureLoc = -1;
int bgTexW = 0, bgTexH = 0;       // taille actuellement allouée pour la texture
bool bgEnabled = true;            // passthrough actif par défaut
bool bgDirty = false;             // un nouveau frame attend d'être uploadé
cv::Mat bgPixels;                 // dernier frame en RGB, déjà retourné verticalement

// Mode VR : skybox (croix 4x3) à la place du fond caméra.
GLuint skyProgram = 0, skyTexture = 0;
GLint skyTextureLoc = -1, skyInvProjLoc = -1, skyInsetLoc = -1;
int skyFace = 0;                  // côté d'une face (px)
bool vrMode = false;

// --- Jeu de rythme (rendu par sprites texturés) ---
struct SpriteTex {
  GLuint id = 0;
  int w = 0;
  int h = 0;
};

GLuint spriteProgram = 0, spriteVao = 0, spriteVbo = 0;
GLint spriteMvpLoc = -1, spriteTintLoc = -1, spriteTextureLoc = -1, spriteAlphaLoc = -1;

// Vue des notes : temps d'approche (s) ; couloirs jusqu'aux bords de l'image, ou courts
// (départ 20 mm après le bord de la feuille, ancien rendu). Touche V.
double viewApproach = 2.0;
bool viewWide = true;
// Projection x vue des sprites du jeu : la caméra (fenêtre) ou la vue de dessus (miroir).
glm::mat4 drawVP(1.f);
// Jeu en vue de dessus fixe (touche G) au lieu de suivre la pose de la feuille.
bool flatGame = false;
// Rapport largeur/hauteur de la vue caméra (voir glCubeInit).
float baseAspect = 4.f / 3.f;
// Couleur dominante des flèches Arrow-note/<dir>.png.
const glm::vec3 DIR_COLOR[4] = {
    {0.96f, 0.70f, 0.34f}, {0.31f, 0.80f, 0.89f}, {0.78f, 0.35f, 0.68f}, {0.78f, 0.35f, 0.68f}};
bool rhythmReady = false;

SpriteTex noteTex[4];
SpriteTex holdBodyTex, holdTailTex;
SpriteTex judgeTex[4];
SpriteTex judgePressedTex[4];
SpriteTex judgementTex[5];   // Perfect, Great, Good, Bad, Miss
SpriteTex digitTex[10];
SpriteTex whiteTex;          // 1x1 blanc pour les rectangles colorés (barre HP, fonds)

const reva::RhythmGame* gamePtr = nullptr;
const reva::TiltDetector* tiltPtr = nullptr;
double gameNow = 0.0;

// Entrées clavier (remplies par le callback GLFW, consommées par main).
struct KeyEvent { int dir; bool press; };
std::deque<KeyEvent> tapQueue;
std::array<bool, 4> keyHeld = {false, false, false, false};
bool resetRequested = false;
bool passthroughToggleRequested = false;
bool pauseToggleRequested = false;
bool tiltPlaneToggleRequested = false;
bool flatGameToggleRequested = false;
std::set<int> pressedKeys;   // autres touches, lues par glPollKey
bool textInput = false;      // saisie du pseudo : lettres lues comme du texte
std::string typedText;       // UTF-8, '\b' pour effacer

// HUD texte (plein écran, par-dessus la scène) : redessiné seulement s'il change.
std::vector<std::string> hudLines;
bool hudDirty = false;
SpriteTex hudTex;

// Mapping des directions validé sur les assets :
// les PNG Arrow-note/<dir>.png sont DÉJÀ orientés et colorés par direction.
// On les dessine donc sans rotation supplémentaire (sinon double rotation) ; le
// résultat visuel est bien : up -> +Y de la feuille, down -> -Y, left -> -X,
// right -> +X. Vérifié : le canal alpha de down.png = up.png tourné de 180°, etc.
// (Les réceptacles Arrows-judge/<dir>.png sont eux aussi déjà orientés.)

const int N_SHEET_TRIS = 6;

GLuint compileShader(GLenum type, const char* src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[512];
    glGetShaderInfoLog(s, 512, nullptr, log);
    std::cerr << "Erreur shader :\n" << log << std::endl;
  }
  return s;
}

// Prépare le programme + le quad du fond caméra (appelé par glCubeInit).
void initBackground() {
  GLuint vs = compileShader(GL_VERTEX_SHADER, bgVertexSrc);
  GLuint fs = compileShader(GL_FRAGMENT_SHADER, bgFragmentSrc);
  bgProgram = glCreateProgram();
  glAttachShader(bgProgram, vs);
  glAttachShader(bgProgram, fs);
  glLinkProgram(bgProgram);
  glDeleteShader(vs);
  glDeleteShader(fs);
  bgTextureLoc = glGetUniformLocation(bgProgram, "uTexture");

  glGenVertexArrays(1, &bgVao);
  glGenBuffers(1, &bgVbo);
  glBindVertexArray(bgVao);
  glBindBuffer(GL_ARRAY_BUFFER, bgVbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof(BG_QUAD), BG_QUAD, GL_STATIC_DRAW);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);
  glEnableVertexAttribArray(0);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// Upload du frame stocké. À appeler avec le contexte OpenGL courant.
void uploadBackground() {
  if (bgPixels.empty()) return;
  if (bgTexture == 0) glGenTextures(1, &bgTexture);

  glBindTexture(GL_TEXTURE_2D, bgTexture);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);  // lignes RGB non alignées sur 4 octets
  const int w = bgPixels.cols, h = bgPixels.rows;
  if (w != bgTexW || h != bgTexH) {
    // (Re)allocation : texture NPOT, filtrage linéaire, pas de mipmaps.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, bgPixels.data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    bgTexW = w;
    bgTexH = h;
  } else {
    // Même taille : chemin rapide, on remplace juste le contenu.
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, bgPixels.data);
  }
  bgDirty = false;
}

// Prépare le programme + le quad partagé des sprites du jeu.
void initSpriteProgram() {
  GLuint vs = compileShader(GL_VERTEX_SHADER, spriteVertexSrc);
  GLuint fs = compileShader(GL_FRAGMENT_SHADER, spriteFragmentSrc);
  spriteProgram = glCreateProgram();
  glAttachShader(spriteProgram, vs);
  glAttachShader(spriteProgram, fs);
  glLinkProgram(spriteProgram);
  glDeleteShader(vs);
  glDeleteShader(fs);
  spriteMvpLoc = glGetUniformLocation(spriteProgram, "uMVP");
  spriteTintLoc = glGetUniformLocation(spriteProgram, "uTint");
  spriteAlphaLoc = glGetUniformLocation(spriteProgram, "uAlpha");
  spriteTextureLoc = glGetUniformLocation(spriteProgram, "uTexture");

  glGenVertexArrays(1, &spriteVao);
  glGenBuffers(1, &spriteVbo);
  glBindVertexArray(spriteVao);
  glBindBuffer(GL_ARRAY_BUFFER, spriteVbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof(SPRITE_QUAD), SPRITE_QUAD, GL_STATIC_DRAW);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);
  glEnableVertexAttribArray(0);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// Texture 1x1 blanche, teintée par uTint pour dessiner des rectangles unis.
void makeWhiteTexture() {
  const unsigned char px[4] = {255, 255, 255, 255};
  glGenTextures(1, &whiteTex.id);
  glBindTexture(GL_TEXTURE_2D, whiteTex.id);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  whiteTex.w = 1;
  whiteTex.h = 1;
}

// Sprite centré en (x, y) dans le plan de la feuille, taillé en millimètres.
// z est l'altitude au-dessus de la feuille ; rotDeg tourne autour de Z.
void drawSprite(const SpriteTex& tex, float x, float y, float z,
                float w, float h, float rotDeg, const glm::vec3& tint, float alpha = 1.f) {
  if (tex.id == 0) return;

  glm::mat4 model(1.f);
  model = glm::translate(model, glm::vec3(x, y, z));
  model = glm::rotate(model, glm::radians(rotDeg), glm::vec3(0.f, 0.f, 1.f));
  model = glm::scale(model, glm::vec3(w, h, 1.f));

  glm::mat4 mvp = drawVP * model;
  glUniformMatrix4fv(spriteMvpLoc, 1, GL_FALSE, glm::value_ptr(mvp));
  glUniform3fv(spriteTintLoc, 1, glm::value_ptr(tint));
  glUniform1f(spriteAlphaLoc, alpha);
  glBindTexture(GL_TEXTURE_2D, tex.id);
  glDrawArrays(GL_TRIANGLES, 0, 6);
}

void drawRect(float x, float y, float z, float w, float h, const glm::vec3& color) {
  drawSprite(whiteTex, x, y, z, w, h, 0.f, color);
}

// Chiffres du score/combo (sprites), hauteur h en mm.
void drawNumber(int value, float x, float y, float h, float z,
                const glm::vec3& tint, bool centered) {
  if (digitTex[0].id == 0) return;

  std::string s = std::to_string(std::abs(value));
  float w = h * (float)digitTex[0].w / (float)digitTex[0].h;
  const float gap = 1.0f;
  float total = s.size() * w + (s.size() - 1) * gap;
  float cx = centered ? x - total * 0.5f : x;

  for (char c : s) {
    int d = c - '0';
    if (d >= 0 && d <= 9)
      drawSprite(digitTex[d], cx + w * 0.5f, y, z, w, h, 0.f, tint);
    cx += w + gap;
  }
}

// Plan de référence du tilt (perpendiculaire à l'axe optique, centré sur la feuille)
// + axes X/Y/Z de la feuille, pour comparer avec le repère OpenCV. Touche T.
void drawTiltReference() {
  if (!hasPose) return;

  // Centre de la feuille = translation de lastModelView.
  const glm::vec3 center(lastModelView[3][0], lastModelView[3][1], lastModelView[3][2]);

  glUseProgram(program);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glDepthMask(GL_FALSE);

  // Plan de référence : orientation identité en repère caméra, taille de la feuille.
  glm::mat4 model = glm::translate(glm::mat4(1.f), center);
  model = glm::scale(model, glm::vec3(sheetW_, sheetH_, 1.f));
  glm::mat4 mvp = proj * model;
  glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, glm::value_ptr(mvp));
  glUniform3fv(colorLoc, 1, glm::value_ptr(TILT_PLANE_COLOR));
  glUniform1f(alphaLoc, 0.20f);
  glBindVertexArray(vao);
  glDrawElements(GL_TRIANGLES, N_SHEET_TRIS, GL_UNSIGNED_INT, (void*)0);

  // Axes de la feuille : colonnes de la rotation de lastModelView, 50 mm.
  const float L = 50.f;
  const glm::vec3 ex(lastModelView[0]);
  const glm::vec3 ey(lastModelView[1]);
  const glm::vec3 ez(lastModelView[2]);
  const glm::vec3 px = center + L * ex;
  const glm::vec3 py = center + L * ey;
  const glm::vec3 pz = center + L * ez;
  const float verts[18] = {
      center.x, center.y, center.z, px.x, px.y, px.z,
      center.x, center.y, center.z, py.x, py.y, py.z,
      center.x, center.y, center.z, pz.x, pz.y, pz.z,
  };

  glBindVertexArray(axisVao);
  glBindBuffer(GL_ARRAY_BUFFER, axisVbo);
  glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
  glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, glm::value_ptr(proj));
  glUniform1f(alphaLoc, 1.f);
  glLineWidth(2.f);
  glUniform3f(colorLoc, 1.f, 0.15f, 0.15f);
  glDrawArrays(GL_LINES, 0, 2);   // X rouge
  glUniform3f(colorLoc, 0.15f, 1.f, 0.15f);
  glDrawArrays(GL_LINES, 2, 2);   // Y vert
  glUniform3f(colorLoc, 0.2f, 0.4f, 1.f);
  glDrawArrays(GL_LINES, 4, 2);   // Z bleu
  glLineWidth(1.f);

  glBindVertexArray(0);
  glDepthMask(GL_TRUE);
  glEnable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
}

// Callback GLFW (fenêtre OpenGL) : taps, état des touches, commandes globales.
bool captureRequested = false;

// GLFW donne la touche à sa place sur un clavier QWERTY US : sur un AZERTY, la touche
// marquée « A » arrive en GLFW_KEY_Q. On reprend la lettre réellement imprimée sur la
// touche (disposition active) pour que les raccourcis suivent le clavier de l'utilisateur.
int layoutKey(int key, int scancode) {
  if (key == GLFW_KEY_UNKNOWN || (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_EQUAL))
    return key;
  const char* name = glfwGetKeyName(key, scancode);
  if (!name || !name[0] || name[1]) return key;  // pas un caractère imprimable unique
  const char c = (char)std::tolower((unsigned char)name[0]);
  if (c >= 'a' && c <= 'z') return GLFW_KEY_A + (c - 'a');
  if (c >= '0' && c <= '9') return GLFW_KEY_0 + (c - '0');
  return key;
}

bool quitRequested = false;  // touche Q (lettre de la disposition active)

void rhythmKeyCallback(GLFWwindow*, int key, int scancode, int action, int) {
  key = layoutKey(key, scancode);
  int dir = -1;
  switch (key) {
    case GLFW_KEY_UP:    dir = 0; break;
    case GLFW_KEY_DOWN:  dir = 1; break;
    case GLFW_KEY_LEFT:  dir = 2; break;
    case GLFW_KEY_RIGHT: dir = 3; break;
    default: break;
  }

  if (dir >= 0) {
    if (action == GLFW_PRESS) {
      tapQueue.push_back({dir, true});
      keyHeld[dir] = true;
    } else if (action == GLFW_RELEASE) {
      tapQueue.push_back({dir, false});
      keyHeld[dir] = false;
    }
    return;
  }

  if (textInput) {  // saisie : les raccourcis (Q quitte, M menu...) sont désactivés
    if (key == GLFW_KEY_BACKSPACE && action != GLFW_RELEASE) typedText += '\b';
    if (key != GLFW_KEY_ENTER && key != GLFW_KEY_KP_ENTER && key != GLFW_KEY_TAB &&
        key != GLFW_KEY_F12)
      return;
  }

  if (action != GLFW_PRESS) return;
  pressedKeys.insert(key);
  if (key == GLFW_KEY_R) resetRequested = true;
  if (key == GLFW_KEY_P) passthroughToggleRequested = true;  // B (mode VR) : via glPollKey
  if (key == GLFW_KEY_SPACE) pauseToggleRequested = true;
  if (key == GLFW_KEY_T) tiltPlaneToggleRequested = true;
  if (key == GLFW_KEY_G) flatGameToggleRequested = true;
  if (key == GLFW_KEY_F12) captureRequested = true;
  if (key == GLFW_KEY_Q) quitRequested = true;
}

// Callback GLFW : caractère tapé, selon la disposition du clavier. Au-delà de U+07FF (pas
// de lettre utile au pseudo), ignoré.
void textCallback(GLFWwindow*, unsigned int c) {
  if (!textInput) return;
  if (c < 0x80) {
    typedText += (char)c;
  } else if (c < 0x800) {
    typedText += (char)(0xC0 | (c >> 6));
    typedText += (char)(0x80 | (c & 0x3F));
  }
}

// Capture de la fenêtre en PNG (F12, ou toutes les REVA_CAPTURE_EVERY secondes).
void saveFramebuffer(int w, int h) {
  static int index = 0;
  cv::Mat rgb(h, w, CV_8UC3), bgr;
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data);
  cv::flip(rgb, rgb, 0);
  cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
  char name[64];
  std::snprintf(name, sizeof(name), "capture_%03d.png", index++);
  if (cv::imwrite(name, bgr)) std::cout << "Capture : " << name << std::endl;
}

// Texte du HUD -> texture RGBA de la taille de la fenêtre (cv::putText : ASCII seul).
void uploadHud(int w, int h) {
  cv::Mat rgba(h, w, CV_8UC4, cv::Scalar(0, 0, 0, 0));
  // Interligne réduit (et texte avec) si toutes les lignes ne tiennent pas (menus).
  const int lineCount = std::max<int>(1, (int)hudLines.size());
  const double fit = std::min(1.0, (h * 0.95) / (36.0 * h / 480.0 * lineCount));
  const double scale = h / 480.0 * 0.8 * std::max(0.6, fit);
  const int step = (int)(36 * h / 480.0 * fit);
  int y = h / 2 - step * ((int)hudLines.size() - 1) / 2;
  for (const std::string& line : hudLines) {
    if (line.empty()) { y += step; continue; }  // ligne vide : simple espacement
    int base = 0;
    const cv::Size s = cv::getTextSize(line, cv::FONT_HERSHEY_SIMPLEX, scale, 2, &base);
    const cv::Point org((w - s.width) / 2, y);
    cv::rectangle(rgba, org + cv::Point(-8, base + 2),
                  org + cv::Point(s.width + 8, -s.height - 6),
                  cv::Scalar(0, 0, 0, 170), cv::FILLED);
    cv::putText(rgba, line, org, cv::FONT_HERSHEY_SIMPLEX, scale,
                cv::Scalar(255, 255, 255, 255), 2);
    y += step;
  }
  cv::flip(rgba, rgba, 0);

  if (!hudTex.id) {
    glGenTextures(1, &hudTex.id);
    glBindTexture(GL_TEXTURE_2D, hudTex.id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  }
  glBindTexture(GL_TEXTURE_2D, hudTex.id);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data);
  hudDirty = false;
}

void drawHud(int w, int h) {
  if (hudLines.empty() || !rhythmReady) return;
  if (hudDirty) uploadHud(w, h);
  glUseProgram(spriteProgram);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, hudTex.id);
  glUniform1i(spriteTextureLoc, 0);
  glUniform3f(spriteTintLoc, 1.f, 1.f, 1.f);
  glUniform1f(spriteAlphaLoc, 1.f);
  const glm::mat4 full = glm::scale(glm::mat4(1.f), glm::vec3(2.f, 2.f, 1.f));
  glUniformMatrix4fv(spriteMvpLoc, 1, GL_FALSE, glm::value_ptr(full));
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glBindVertexArray(spriteVao);
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glBindVertexArray(0);
  glEnable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
}

// Panneau d'informations (FPS...), en haut à gauche : texture à la taille du texte,
// dessinée à sa taille en pixels dans la fenêtre comme dans l'image du casque.
std::vector<std::string> infoLines;
bool infoDirty = false;
SpriteTex infoTex;

void uploadInfo() {
  const double scale = 0.5;
  const int thick = 1, pad = 6;
  int lineH = 0, maxW = 0;
  for (const std::string& line : infoLines) {
    int base = 0;
    const cv::Size s = cv::getTextSize(line, cv::FONT_HERSHEY_SIMPLEX, scale, thick, &base);
    maxW = std::max(maxW, s.width);
    lineH = std::max(lineH, s.height + base + 4);
  }
  const int w = maxW + 2 * pad, h = lineH * (int)infoLines.size() + 2 * pad;
  cv::Mat rgba(h, w, CV_8UC4, cv::Scalar(0, 0, 0, 170));
  int y = pad + lineH - 6;
  for (const std::string& line : infoLines) {
    cv::putText(rgba, line, {pad, y}, cv::FONT_HERSHEY_SIMPLEX, scale,
                cv::Scalar(120, 255, 120, 255), thick, cv::LINE_AA);
    y += lineH;
  }
  cv::flip(rgba, rgba, 0);
  if (!infoTex.id) {
    glGenTextures(1, &infoTex.id);
    glBindTexture(GL_TEXTURE_2D, infoTex.id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }
  glBindTexture(GL_TEXTURE_2D, infoTex.id);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data);
  infoTex.w = w;
  infoTex.h = h;
  infoDirty = false;
}

// w, h : taille de la cible (fenêtre ou image du casque), en pixels.
void drawInfo(int w, int h) {
  if (infoLines.empty() || !rhythmReady) return;
  if (infoDirty) uploadInfo();
  const float sx = 2.f * infoTex.w / w, sy = 2.f * infoTex.h / h;
  const float margin = 8.f;
  glm::mat4 m = glm::translate(glm::mat4(1.f),
      glm::vec3(-1.f + 2.f * margin / w + sx / 2, 1.f - 2.f * margin / h - sy / 2, 0.f));
  m = glm::scale(m, glm::vec3(sx, sy, 1.f));
  glUseProgram(spriteProgram);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, infoTex.id);
  glUniform1i(spriteTextureLoc, 0);
  glUniform3f(spriteTintLoc, 1.f, 1.f, 1.f);
  glUniform1f(spriteAlphaLoc, 1.f);
  glUniformMatrix4fv(spriteMvpLoc, 1, GL_FALSE, glm::value_ptr(m));
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glBindVertexArray(spriteVao);
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glBindVertexArray(0);
  glEnable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
}

glm::mat4 projectionFromK(const cv::Mat& K, int W, int H, float near, float far) {
  float fx = (float)K.at<double>(0, 0), fy = (float)K.at<double>(1, 1);
  float cx = (float)K.at<double>(0, 2), cy = (float)K.at<double>(1, 2);
  glm::mat4 P(0.f);              
  P[0][0] = 2.f * fx / W;      
  P[2][0] = 2.f * cx / W - 1.f; 
  P[1][1] = -2.f * fy / H;     
  P[2][1] = 1.f - 2.f * cy / H;  
  P[2][2] = (far + near) / (far - near);  
  P[3][2] = -2.f * far * near / (far - near);
  P[2][3] = 1.f;              
  return P;
}

glm::mat4 modelViewFromPose(const cv::Mat& rvec, const cv::Mat& tvec) {
  cv::Mat R;
  cv::Rodrigues(rvec, R);
  glm::mat4 M(1.f);
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) M[c][r] = (float)R.at<double>(r, c);
    M[3][r] = (float)tvec.at<double>(r);
  }
  return M;
}

// ---------------------------------------------------------------------------------------
// Scène AR de démonstration (touche C) : cube éclairé posé sur la feuille, axes X/Y/Z et
// cercles aux 4 coins, avec le code couleur de reva::config::CORNER_RGB.
// ---------------------------------------------------------------------------------------

// Éclairage Blinn-Phong en repère caméra (OpenCV : x droite, y bas, z devant).
const char* litVertexSrc = R"(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
uniform mat4 uMVP;
uniform mat4 uMV;
out vec3 vPos;
out vec3 vNormal;
void main() {
  vPos = (uMV * vec4(aPos, 1.0)).xyz;
  vNormal = mat3(uMV) * aNormal;   // uMV est rigide : pas besoin d'inverse-transposée
  gl_Position = uMVP * vec4(aPos, 1.0);
}
)";

const char* litFragmentSrc = R"(
#version 330 core
in vec3 vPos;
in vec3 vNormal;
uniform vec3 uColor;
uniform vec3 uLightPos;   // repère caméra (mm)
uniform float uAlpha;
out vec4 FragColor;
void main() {
  vec3 N = normalize(vNormal);
  vec3 V = normalize(-vPos);
  if (dot(N, V) < 0.0) N = -N;
  vec3 L = normalize(uLightPos - vPos);
  vec3 H = normalize(L + V);
  float ambient = 0.40;
  float diffuse = 0.60 * max(dot(N, L), 0.0);
  float specular = 0.45 * pow(max(dot(N, H), 0.0), 48.0);
  FragColor = vec4(uColor * (ambient + diffuse) + vec3(specular), uAlpha);
}
)";

GLuint litProgram = 0, cubeVao = 0, cubeVbo = 0, edgeVao = 0, edgeVbo = 0;
GLuint circleVao = 0, circleVbo = 0;
GLint litMvpLoc = -1, litMvLoc = -1, litColorLoc = -1, litLightLoc = -1, litAlphaLoc = -1;
const int CIRCLE_SEGMENTS = 40;
bool arSceneEnabled = false;

GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
  GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
  GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
  GLuint p = glCreateProgram();
  glAttachShader(p, vs);
  glAttachShader(p, fs);
  glLinkProgram(p);
  glDeleteShader(vs);
  glDeleteShader(fs);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[512];
    glGetProgramInfoLog(p, 512, nullptr, log);
    std::cerr << "Erreur d'edition de liens du shader :\n" << log << std::endl;
  }
  return p;
}

void initArScene() {
  litProgram = linkProgram(litVertexSrc, litFragmentSrc);
  litMvpLoc = glGetUniformLocation(litProgram, "uMVP");
  litMvLoc = glGetUniformLocation(litProgram, "uMV");
  litColorLoc = glGetUniformLocation(litProgram, "uColor");
  litLightLoc = glGetUniformLocation(litProgram, "uLightPos");
  litAlphaLoc = glGetUniformLocation(litProgram, "uAlpha");

  // Cube unité [-0.5, 0.5]² x [0, 1] : base sur la feuille, Z vers la caméra.
  // 6 faces x 2 triangles x 3 sommets, (position, normale).
  struct Face { glm::vec3 n, u, v; };
  const Face faces[6] = {
      {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},  {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}},
      {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},  {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
      {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}},  {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
  };
  std::vector<float> cube;
  const glm::vec3 centre(0.f, 0.f, 0.5f);
  for (const Face& f : faces) {
    const glm::vec3 c = centre + 0.5f * f.n;
    const glm::vec3 q[4] = {c - 0.5f * f.u - 0.5f * f.v, c + 0.5f * f.u - 0.5f * f.v,
                            c + 0.5f * f.u + 0.5f * f.v, c - 0.5f * f.u + 0.5f * f.v};
    const int idx[6] = {0, 1, 2, 2, 3, 0};
    for (int i : idx) {
      cube.insert(cube.end(), {q[i].x, q[i].y, q[i].z, f.n.x, f.n.y, f.n.z});
    }
  }
  glGenVertexArrays(1, &cubeVao);
  glGenBuffers(1, &cubeVbo);
  glBindVertexArray(cubeVao);
  glBindBuffer(GL_ARRAY_BUFFER, cubeVbo);
  glBufferData(GL_ARRAY_BUFFER, cube.size() * sizeof(float), cube.data(), GL_STATIC_DRAW);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(3 * sizeof(float)));
  glEnableVertexAttribArray(1);

  // Arêtes du même cube (12 segments) pour le contour.
  // Légèrement plus grandes que les faces : pas de scintillement (z-fighting).
  const float e = 0.504f, top = 1.004f;
  const glm::vec3 p[8] = {{-e, -e, 0}, {e, -e, 0}, {e, e, 0}, {-e, e, 0},
                          {-e, -e, top}, {e, -e, top}, {e, e, top}, {-e, e, top}};
  std::vector<float> edges;
  for (int i = 0; i < 4; ++i) {
    const int pairs[3][2] = {{i, (i + 1) % 4}, {i + 4, (i + 1) % 4 + 4}, {i, i + 4}};
    for (const auto& pr : pairs)
      for (int k : pr) edges.insert(edges.end(), {p[k].x, p[k].y, p[k].z});
  }
  glGenVertexArrays(1, &edgeVao);
  glGenBuffers(1, &edgeVbo);
  glBindVertexArray(edgeVao);
  glBindBuffer(GL_ARRAY_BUFFER, edgeVbo);
  glBufferData(GL_ARRAY_BUFFER, edges.size() * sizeof(float), edges.data(), GL_STATIC_DRAW);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
  glEnableVertexAttribArray(0);

  // Disque unité (éventail de triangles), utilisé pour les coins et le témoin REC.
  std::vector<float> circle = {0.f, 0.f, 0.f};
  for (int i = 0; i <= CIRCLE_SEGMENTS; ++i) {
    const float a = 2.f * 3.14159265f * i / CIRCLE_SEGMENTS;
    circle.insert(circle.end(), {std::cos(a), std::sin(a), 0.f});
  }
  glGenVertexArrays(1, &circleVao);
  glGenBuffers(1, &circleVbo);
  glBindVertexArray(circleVao);
  glBindBuffer(GL_ARRAY_BUFFER, circleVbo);
  glBufferData(GL_ARRAY_BUFFER, circle.size() * sizeof(float), circle.data(), GL_STATIC_DRAW);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
  glEnableVertexAttribArray(0);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// Disque plein dans le plan XY du modèle donné (programme de base, uMVP).
void drawDisc(const glm::mat4& mvp, const glm::vec3& color, float alpha = 1.f) {
  glUseProgram(program);
  glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, glm::value_ptr(mvp));
  glUniform3fv(colorLoc, 1, glm::value_ptr(color));
  glUniform1f(alphaLoc, alpha);
  glBindVertexArray(circleVao);
  glDrawArrays(GL_TRIANGLE_FAN, 0, CIRCLE_SEGMENTS + 2);
  glBindVertexArray(0);
}

void drawArScene() {
  if (!hasPose || !arSceneEnabled) return;
  using namespace reva::config;
  const glm::mat4 mv = lastModelView;

  // 1) Cercles aux coins (anneau blanc + disque coloré), juste au-dessus de la feuille.
  glDisable(GL_DEPTH_TEST);
  const glm::vec2 corners[4] = {{-sheetW_ / 2, sheetH_ / 2}, {sheetW_ / 2, sheetH_ / 2},
                                {sheetW_ / 2, -sheetH_ / 2}, {-sheetW_ / 2, -sheetH_ / 2}};
  for (int i = 0; i < 4; ++i) {
    glm::mat4 m = glm::translate(glm::mat4(1.f), glm::vec3(corners[i], 0.5f));
    drawDisc(proj * mv * glm::scale(m, glm::vec3(AR_CORNER_RADIUS_MM * 1.25f)), glm::vec3(1.f));
    const glm::vec3 c(CORNER_RGB[i][0], CORNER_RGB[i][1], CORNER_RGB[i][2]);
    drawDisc(proj * mv * glm::scale(m, glm::vec3(AR_CORNER_RADIUS_MM)), c);
  }
  glEnable(GL_DEPTH_TEST);

  // 2) Cube éclairé (Blinn-Phong), la lumière est au-dessus à gauche de la caméra.
  glClear(GL_DEPTH_BUFFER_BIT);  // le cube n'est caché que par lui-même
  const glm::mat4 cubeModel = glm::scale(glm::mat4(1.f),
      glm::vec3(AR_CUBE_SIDE_MM, AR_CUBE_SIDE_MM, AR_CUBE_SIDE_MM));
  const glm::mat4 cubeMv = mv * cubeModel;
  glUseProgram(litProgram);
  glUniformMatrix4fv(litMvpLoc, 1, GL_FALSE, glm::value_ptr(proj * cubeMv));
  glUniformMatrix4fv(litMvLoc, 1, GL_FALSE, glm::value_ptr(cubeMv));
  glUniform3f(litColorLoc, 0.95f, 0.55f, 0.15f);
  glUniform3f(litLightLoc, -300.f, -500.f, -200.f);  // en haut à gauche, derrière la caméra
  glUniform1f(litAlphaLoc, 1.f);
  glBindVertexArray(cubeVao);
  glDrawArrays(GL_TRIANGLES, 0, 36);

  // Contour du cube.
  glUseProgram(program);
  glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, glm::value_ptr(proj * cubeMv));
  glUniform3f(colorLoc, 0.1f, 0.05f, 0.f);
  glUniform1f(alphaLoc, 1.f);
  glDepthFunc(GL_LEQUAL);
  glBindVertexArray(edgeVao);
  glLineWidth(2.f);
  glDrawArrays(GL_LINES, 0, 24);
  glDepthFunc(GL_LESS);

  // 3) Axes du repère de la feuille (X rouge, Y vert, Z bleu), depuis son centre.
  const float L = AR_AXIS_LENGTH_MM;
  const float verts[18] = {0, 0, 0, L, 0, 0, 0, 0, 0, 0, L, 0, 0, 0, 0, 0, 0, L};
  glDisable(GL_DEPTH_TEST);
  glBindVertexArray(axisVao);
  glBindBuffer(GL_ARRAY_BUFFER, axisVbo);
  glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
  glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, glm::value_ptr(proj * mv));
  glLineWidth(3.f);
  glUniform3f(colorLoc, 1.f, 0.15f, 0.15f);
  glDrawArrays(GL_LINES, 0, 2);
  glUniform3f(colorLoc, 0.15f, 1.f, 0.15f);
  glDrawArrays(GL_LINES, 2, 2);
  glUniform3f(colorLoc, 0.2f, 0.4f, 1.f);
  glDrawArrays(GL_LINES, 4, 2);
  glLineWidth(1.f);
  glBindVertexArray(0);
  glEnable(GL_DEPTH_TEST);
}

void closeArScene() {
  glDeleteProgram(litProgram);
  const GLuint vaos[3] = {cubeVao, edgeVao, circleVao};
  const GLuint vbos[3] = {cubeVbo, edgeVbo, circleVbo};
  glDeleteVertexArrays(3, vaos);
  glDeleteBuffers(3, vbos);
  litProgram = cubeVao = cubeVbo = edgeVao = edgeVbo = circleVao = circleVbo = 0;
}

// ---------------------------------------------------------------------------------------
// Mode VR (touche B, option --vr) : skybox derrière la scène. Le ciel est fixe par
// rapport à la caméra, comme la pièce l'est pour une webcam posée : il ne bouge pas quand
// on incline la feuille. Dans le casque, il suit la tête (voir SheetPoseReceiver.cs).
// ---------------------------------------------------------------------------------------
void initSky() {
  int w = 0, h = 0;
  if (!glTexLoad(reva::config::SKYBOX_PATH, &skyTexture, &w, &h)) return;
  if (w * 3 != h * 4) {
    std::cerr << "Skybox ignoree : " << reva::config::SKYBOX_PATH
              << " doit etre une croix 4x3 (" << w << "x" << h << ")" << std::endl;
    glDeleteTextures(1, &skyTexture);
    skyTexture = 0;
    return;
  }
  skyFace = w / 4;
  skyProgram = linkProgram(skyVertexSrc, skyFragmentSrc);
  skyTextureLoc = glGetUniformLocation(skyProgram, "uTexture");
  skyInvProjLoc = glGetUniformLocation(skyProgram, "uInvProj");
  skyInsetLoc = glGetUniformLocation(skyProgram, "uInset");
}

void drawSky() {
  const glm::mat4 invProj = glm::inverse(proj);
  glDisable(GL_DEPTH_TEST);
  glUseProgram(skyProgram);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, skyTexture);
  glUniform1i(skyTextureLoc, 0);
  glUniformMatrix4fv(skyInvProjLoc, 1, GL_FALSE, glm::value_ptr(invProj));
  glUniform1f(skyInsetLoc, 0.5f / skyFace);
  glBindVertexArray(bgVao);  // même quad plein écran que le fond caméra
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glBindVertexArray(0);
  glEnable(GL_DEPTH_TEST);
}

void closeSky() {
  if (skyProgram) glDeleteProgram(skyProgram);
  if (skyTexture) glDeleteTextures(1, &skyTexture);
  skyProgram = skyTexture = 0;
}

// ---------------------------------------------------------------------------------------
// Enregistrement vidéo de la fenêtre (touche E, option --enregistrer) : glReadPixels,
// conversion RGB -> BGR, retournement vertical, redimensionnement, cv::VideoWriter.
// Le fichier est à cadence fixe (RECORD_FPS) et suit le temps réel : une image est
// dupliquée si le rendu ralentit, sautée s'il va plus vite que RECORD_FPS.
// ---------------------------------------------------------------------------------------
cv::VideoWriter recorder;
std::string recordPath;
cv::Size recordSize;
double recordStart = 0.0;
long recordFrames = 0;

void recordFrame(int w, int h) {
  if (!recorder.isOpened()) return;
  const double elapsed = glfwGetTime() - recordStart;
  const long target = (long)(elapsed * reva::config::RECORD_FPS) + 1;
  if (recordFrames >= target) return;  // rendu plus rapide que la vidéo : on saute

  cv::Mat rgb(h, w, CV_8UC3), bgr;
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadBuffer(GL_BACK);
  glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data);
  cv::flip(rgb, rgb, 0);                       // OpenGL : origine en bas à gauche
  cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);   // OpenCV : BGR
  if (bgr.size() != recordSize) cv::resize(bgr, bgr, recordSize, 0, 0, cv::INTER_AREA);
  // Rendu en retard : on rattrape en dupliquant (au plus 5 images d'un coup).
  for (int n = 0; recordFrames < target && n < 5; ++n, ++recordFrames) recorder.write(bgr);
  recordFrames = std::max(recordFrames, target);
}

// Témoin d'enregistrement (point rouge clignotant en haut à droite), dessiné APRÈS la
// lecture des pixels : il n'apparaît pas dans la vidéo.
void drawRecordIndicator(int w, int h) {
  if (!recorder.isOpened() || std::fmod(glfwGetTime(), 1.0) > 0.6) return;
  const float r = 0.035f;
  glm::mat4 m = glm::translate(glm::mat4(1.f), glm::vec3(1.f - 2.f * r, 1.f - 2.f * r * w / h, 0.f));
  m = glm::scale(m, glm::vec3(r, r * w / h, 1.f));
  glDisable(GL_DEPTH_TEST);
  drawDisc(m, glm::vec3(0.95f, 0.1f, 0.1f));
  glEnable(GL_DEPTH_TEST);
}
}

void glCubeSetBackground(const cv::Mat& bgrFrame) {
  if (!bgEnabled || bgrFrame.empty()) return;

  // OpenCV : BGR, origine en haut à gauche. OpenGL : RGB, origine en bas à gauche.
  // On fait la conversion et le retournement ici ; glCubeDraw ne fait plus que l'upload.
  cv::Mat rgb;
  cv::cvtColor(bgrFrame, rgb, cv::COLOR_BGR2RGB);
  cv::flip(rgb, bgPixels, 0);
  bgDirty = true;
}

void glCubeToggleBackground() {
  bgEnabled = !bgEnabled;
}

bool glCubeBackgroundEnabled() {
  return bgEnabled;
}

bool glTexLoad(const std::string& pngPath, GLuint* texOut, int* wOut, int* hOut) {
  cv::Mat img = cv::imread(pngPath, cv::IMREAD_UNCHANGED);
  if (img.empty()) {
    std::cerr << "Texture introuvable : " << pngPath << std::endl;
    return false;
  }

  // On garde l'alpha et on convertit BGRA/BGR -> RGBA, puis retournement vertical
  // pour passer de l'origine OpenCV (haut-gauche) à celle d'OpenGL (bas-gauche).
  cv::Mat rgba;
  if (img.channels() == 4)      cv::cvtColor(img, rgba, cv::COLOR_BGRA2RGBA);
  else if (img.channels() == 3) cv::cvtColor(img, rgba, cv::COLOR_BGR2RGBA);
  else if (img.channels() == 1) cv::cvtColor(img, rgba, cv::COLOR_GRAY2RGBA);
  else return false;
  cv::flip(rgba, rgba, 0);

  GLuint tex = 0;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rgba.cols, rgba.rows, 0,
               GL_RGBA, GL_UNSIGNED_BYTE, rgba.data);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  *texOut = tex;
  if (wOut) *wOut = rgba.cols;
  if (hOut) *hOut = rgba.rows;
  return true;
}

bool glRhythmInit() {
  initSpriteProgram();
  makeWhiteTexture();

  const char* dirNames[4] = {"up", "down", "left", "right"};
  const char* judgementFiles[5] = {
      "mania-hit300g-0.png",  // Perfect
      "mania-hit300.png",     // Great
      "mania-hit100.png",     // Good
      "mania-hit50.png",      // Bad
      "mania-hit0.png",       // Miss (PNG transparent)
  };

  bool ok = true;
  for (int i = 0; i < 4; ++i) {
    std::string d(dirNames[i]);
    ok &= glTexLoad("../assets/Arrow-note/" + d + ".png",
                    &noteTex[i].id, &noteTex[i].w, &noteTex[i].h);
    ok &= glTexLoad("../assets/Arrows-judge/" + d + ".png",
                    &judgeTex[i].id, &judgeTex[i].w, &judgeTex[i].h);
    ok &= glTexLoad("../assets/Arrows-judge/" + d + "-pressed.png",
                    &judgePressedTex[i].id, &judgePressedTex[i].w, &judgePressedTex[i].h);
  }
  ok &= glTexLoad("../assets/Arrow-note/LNB.png",
                  &holdBodyTex.id, &holdBodyTex.w, &holdBodyTex.h);
  ok &= glTexLoad("../assets/Arrow-note/lnt.png",
                  &holdTailTex.id, &holdTailTex.w, &holdTailTex.h);
  for (int i = 0; i < 5; ++i)
    ok &= glTexLoad("../assets/mania-judge/" + std::string(judgementFiles[i]),
                    &judgementTex[i].id, &judgementTex[i].w, &judgementTex[i].h);
  for (int d = 0; d < 10; ++d)
    ok &= glTexLoad("../assets/digits/default-" + std::to_string(d) + ".png",
                    &digitTex[d].id, &digitTex[d].w, &digitTex[d].h);

  rhythmReady = ok;
  if (!ok) std::cerr << "Certaines textures du jeu sont manquantes." << std::endl;
  return ok;
}

// Couche jeu (sprites dans le repère feuille), vue à travers drawVP.
static void drawRhythmLayer(const reva::RhythmGame& game, const reva::TiltDetector* tilt,
                     double nowSec, const std::array<bool, 4>& keys) {
  // Mise en page en millimètres dans le repère feuille aligné écran. Les bords sont
  // à ±sheetW_/2 et ±sheetH_/2 : les couloirs suivent donc le portrait/paysage.
  const float halfW = sheetW_ * 0.5f;
  const float halfH = sheetH_ * 0.5f;
  const float NOTE_SIZE = 55.f;
  const float JUDGE_SIZE = 84.f;       // plus grand que la flèche continue
  const float Z_JUDGE = 0.5f;
  const float Z_NOTE = 0.6f;
  const float Z_UI = 1.0f;

  // Les PNG Arrow-note/<dir>.png et Arrows-judge/<dir>.png sont DÉJÀ orientés
  // (et colorés) par direction : on les dessine donc à rotation 0.
  // Table logique équivalente si l'on partait de la texture "up" seule :
  // up 0°, down 180°, left +90° (antihoraire), right -90° (horaire).

  glUseProgram(spriteProgram);
  glUniform1i(spriteTextureLoc, 0);
  glActiveTexture(GL_TEXTURE0);
  glBindVertexArray(spriteVao);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  // Le jeu est un calque toujours visible : on coupe le test de profondeur, et on
  // dessine du plus loin au plus proche.
  glDisable(GL_DEPTH_TEST);

  const glm::vec3 white(1.f);

  const double tiltAngle = tilt ? tilt->angleDeg() : 0.0;
  // angleDeg est horaire positif (0 = haut, 90 = droite) ; glm::rotate positif
  // est antihoraire -> on inverse pour que la pointe suive bien l'inclinaison.
  const float spriteAngle = -(float)tiltAngle;

  // Direction active : inclinaison OU clavier debug. Sert au réceptacle.
  int activeDir = -1;
  for (int d = 0; d < 4; ++d) {
    if ((tilt && tilt->active(d)) || keys[d]) {
      activeDir = d;
      break;
    }
  }

  // Couloirs : longueur FIXE en mm, identique pour les 4 directions, donc vitesse de
  // note constante. (La calculer d'après le bord de l'image la faisait varier avec la
  // perspective : en penchant la feuille, un côté ralentissait et l'opposé accélérait.)
  // Vue courte : départ juste après le bord de la feuille.
  const float WIDE_REACH = 300.f;  // tient dans la zone envoyée au casque (3 x la feuille)
  float reach[4];
  for (int d = 0; d < 4; ++d)
    reach[d] = viewWide ? WIDE_REACH : reva::laneEdge(d, halfW, halfH) + 20.f;

  // 0) Rails : points lumineux du bord de la feuille au bord de l'image.
  if (viewWide) {
    for (int d = 0; d < 4; ++d) {
      const float edge = reva::laneEdge(d, halfW, halfH);
      const reva::Vec2f o = reva::laneOutward(d);
      for (float dist = edge + 12.f; dist < reach[d]; dist += 18.f) {
        const float far = (dist - edge) / std::max(1.f, reach[d] - edge);
        drawSprite(whiteTex, o.x * dist, o.y * dist, 0.3f, 5.f, 5.f, 45.f, DIR_COLOR[d],
                   0.65f - 0.45f * far);
      }
    }
  }

  // 1) Réceptacle central. Choix simple : toujours affiché. Il prend la direction
  //    active (version pressed) ou suit l'angle continu quand rien n'est actif.
  if (activeDir >= 0)
    drawSprite(judgePressedTex[activeDir], 0.f, 0.f, Z_JUDGE,
               JUDGE_SIZE, JUDGE_SIZE, 0.f, white);
  else
    drawSprite(judgeTex[0], 0.f, 0.f, Z_JUDGE,
               JUDGE_SIZE, JUDGE_SIZE, spriteAngle, white);

  // 2) Notes, de la plus lointaine à la plus proche. Elles arrivent au centre
  //    exactement à hitTime, à vitesse constante (par couloir).
  const double approach = viewApproach > 0.0 ? viewApproach : 1.5;
  const auto& notes = game.notes();
  for (auto it = notes.rbegin(); it != notes.rend(); ++it) {
    const reva::Note& n = *it;
    if (n.judged || n.dir < 0 || n.dir > 3) continue;
    double remaining = (n.hitTime - nowSec) / approach;
    if (remaining > 1.0) continue;
    if (n.holding) remaining = std::max(remaining, 0.0);  // la tête attend au centre
    else if (remaining < -0.2) continue;
    // Apparition en fondu au départ du couloir.
    const float alpha = (float)std::min(1.0, (1.0 - remaining) / 0.08);
    const float L = reach[n.dir];
    const reva::Vec2f o = reva::laneOutward(n.dir);

    if (n.isHold()) {
      // Corps + queue, de la tête vers le bord d'où vient la note.
      const double tailRemaining = std::min(1.0, (n.endTime - nowSec) / approach);
      const float headD = (float)remaining * L;
      const float tailD = (float)std::max(remaining, tailRemaining) * L;
      const float len = tailD - headD;
      if (len > 1.f) {
        // Pointe de lnt.png vers le bas (-Y) : on la tourne vers l'extérieur.
        const float rot[4] = {180.f, 0.f, -90.f, 90.f};
        // Relâchée (délai de grâce) : grisée.
        const glm::vec3 tint = n.releasedAt >= 0.0 ? glm::vec3(0.45f) : white;
        const float BODY_W = 38.f;
        // La queue n'est visible qu'une fois entrée ; avant, le corps sort de l'image.
        const float tailLen = tailRemaining < 1.0
            ? std::min(len, BODY_W * (float)holdTailTex.h / (float)std::max(1, holdTailTex.w))
            : 0.f;
        const float bodyLen = len - tailLen;
        const float bodyC = headD + bodyLen * 0.5f, tailC = tailD - tailLen * 0.5f;
        if (bodyLen > 0.f)
          drawSprite(holdBodyTex, o.x * bodyC, o.y * bodyC, Z_NOTE, BODY_W, bodyLen,
                     rot[n.dir], tint, alpha);
        if (tailLen > 0.f)
          drawSprite(holdTailTex, o.x * tailC, o.y * tailC, Z_NOTE, BODY_W, tailLen,
                     rot[n.dir], tint, alpha);
      }
    }
    const reva::Vec2f p = reva::lanePoint(n.dir, L, remaining);
    drawSprite(noteTex[n.dir], p.x, p.y, Z_NOTE, NOTE_SIZE, NOTE_SIZE, 0.f, white, alpha);
  }

  // 4) Jugement courant, au centre de la feuille pendant 0,4 s.
  if (game.hasJudgement() && nowSec - game.lastJudgementTime() <= 0.4) {
    const SpriteTex& t = judgementTex[game.lastJudgement()];
    float ih = 70.f;
    float iw = ih * (float)t.w / (float)(t.h > 0 ? t.h : 1);
    drawSprite(t, 0.f, 0.f, 2.0f, iw, ih, 0.f, white);
  }

  // 5) Score en chiffres, coin haut-gauche de la feuille.
  const float digitH = 10.f;
  drawNumber(game.score(), -halfW + 8.f, halfH - 17.f, digitH, Z_UI, white, false);

  // 6) Combo au centre-haut, à partir de 2.
  if (game.combo() >= 2)
    drawNumber(game.combo(), 0.f, halfH - 17.f, digitH, Z_UI, white, true);

  // 7) Barre de HP en haut de la feuille (vert -> rouge), proportionnelle à la largeur.
  const float barW = sheetW_ * 0.67f, barH = 6.f, barY = halfH - 5.f;
  drawRect(0.f, barY, Z_UI, barW, barH, glm::vec3(0.1f, 0.1f, 0.1f));
  float ratio = (float)game.hp() / 100.f;
  ratio = std::max(0.f, std::min(1.f, ratio));
  glm::vec3 hpColor = glm::mix(glm::vec3(0.9f, 0.15f, 0.15f),
                               glm::vec3(0.15f, 0.85f, 0.2f), ratio);
  drawRect(-barW * 0.5f + barW * ratio * 0.5f, barY, Z_UI + 0.1f,
           barW * ratio, barH, hpColor);

  glEnable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  glBindVertexArray(0);
}

void glRhythmDraw(const reva::RhythmGame& game, const reva::TiltDetector* tilt,
                  double nowSec, const std::array<bool, 4>& keys) {
  if (!rhythmReady || (!hasPose && !flatGame)) return;
  if (flatGame) {
    // Vue de dessus fixe, indépendante de la feuille (touche G) : plus facile à lire quand
    // la caméra voit la feuille de dessus ou de biais. Cadrage centré sur la feuille,
    // au rapport de la fenêtre de rendu.
    const float halfH = std::max(sheetH_ * 0.8f, sheetW_ * 0.8f / baseAspect);
    const float halfW = halfH * baseAspect;
    drawVP = glm::ortho(-halfW, halfW, -halfH, halfH, -100.f, 100.f);
  } else {
    drawVP = proj * lastModelView;
  }
  drawRhythmLayer(game, tilt, nowSec, keys);
}

// --- Miroir pour le casque -------------------------------------------------------
// La couche jeu de la fenêtre (mêmes sprites, même HUD) est redessinée vue de dessus,
// dans une zone de MIRROR_SPAN fois la feuille, puis relue en RGBA. Le casque la plaque
// sur la feuille : il affiche exactement ce que montre l'écran.
namespace {
  const float MIRROR_SPAN = 3.f;       // zone = 3 x la feuille (notes depuis ses bords)
  const float MIRROR_PX_PER_MM = 1.f;
  const double MIRROR_PERIOD = 1.0 / 30.0;
  bool mirrorEnabled = false;
  GLuint mirrorFbo = 0, mirrorTex = 0;
  int mirrorW = 0, mirrorH = 0;
  double mirrorLast = -1.0;
  MirrorFrame mirrorOut;
  bool mirrorReady = false;
}

void glSetMirror(bool enabled) { mirrorEnabled = enabled; }

bool glPollMirrorFrame(MirrorFrame& out) {
  if (!mirrorReady) return false;
  out = mirrorOut;
  mirrorReady = false;
  return true;
}

static void renderMirror(int winW, int winH) {
  const double now = glfwGetTime();
  // Cadence fixe indépendante de l'écran : on avance d'une période (pas "= now", qui
  // arrondirait l'intervalle au multiple supérieur de la frame écran), avec 2 ms de
  // tolérance pour la gigue, et on se recale si on a trop de retard.
  if (now - mirrorLast < MIRROR_PERIOD - 0.002) return;
  mirrorLast = (now - mirrorLast > 2 * MIRROR_PERIOD) ? now : mirrorLast + MIRROR_PERIOD;

  const float regionW = sheetW_ * MIRROR_SPAN, regionH = sheetH_ * MIRROR_SPAN;
  const int w = std::max(16, (int)std::lround(regionW * MIRROR_PX_PER_MM));
  const int h = std::max(16, (int)std::lround(regionH * MIRROR_PX_PER_MM));
  if (!mirrorFbo || w != mirrorW || h != mirrorH) {
    if (!mirrorFbo) glGenFramebuffers(1, &mirrorFbo);
    if (!mirrorTex) glGenTextures(1, &mirrorTex);
    glBindTexture(GL_TEXTURE_2D, mirrorTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, mirrorFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mirrorTex, 0);
    mirrorW = w;
    mirrorH = h;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, mirrorFbo);
  glViewport(0, 0, w, h);
  glClearColor(0.f, 0.f, 0.f, 0.f);  // transparent : le casque voit la vraie feuille
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  drawVP = glm::ortho(-regionW / 2, regionW / 2, -regionH / 2, regionH / 2, -100.f, 100.f);
  std::array<bool, 4> keys;
  glRhythmKeyStates(keys);
  if (vrMode) {
    // Casque en VR : la vraie feuille n'est plus visible, on la dessine sous le jeu.
    glUseProgram(spriteProgram);
    glUniform1i(spriteTextureLoc, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(spriteVao);
    glDisable(GL_DEPTH_TEST);
    drawRect(0.f, 0.f, 0.f, sheetW_, sheetH_, SHEET_COLOR);
  }
  if (gamePtr) drawRhythmLayer(*gamePtr, tiltPtr, gameNow, keys);  // menu : HUD seul
  drawHud(winW, winH);
  drawInfo(w, h);

  mirrorOut.rgba.create(h, w, CV_8UC4);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, mirrorOut.rgba.data);  // bas en haut
  mirrorOut.regionW = regionW;
  mirrorOut.regionH = regionH;
  mirrorReady = true;

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void glRhythmSetView(double approachSec, bool wide) {
  viewApproach = approachSec;
  viewWide = wide;
}

void glRhythmClose() {
  SpriteTex* groups[] = {noteTex, judgeTex, judgePressedTex};
  const int counts[] = {4, 4, 4};
  for (int g = 0; g < 3; ++g)
    for (int i = 0; i < counts[g]; ++i)
      if (groups[g][i].id) glDeleteTextures(1, &groups[g][i].id);

  for (int i = 0; i < 5; ++i)
    if (judgementTex[i].id) glDeleteTextures(1, &judgementTex[i].id);
  for (int i = 0; i < 10; ++i)
    if (digitTex[i].id) glDeleteTextures(1, &digitTex[i].id);
  if (whiteTex.id) glDeleteTextures(1, &whiteTex.id);
  for (SpriteTex* t : {&holdBodyTex, &holdTailTex}) {
    if (t->id) glDeleteTextures(1, &t->id);
    t->id = 0;
  }
  if (hudTex.id) glDeleteTextures(1, &hudTex.id);
  hudTex.id = 0;
  if (infoTex.id) glDeleteTextures(1, &infoTex.id);
  infoTex.id = 0;

  if (spriteVbo) glDeleteBuffers(1, &spriteVbo);
  if (spriteVao) glDeleteVertexArrays(1, &spriteVao);
  if (spriteProgram) glDeleteProgram(spriteProgram);

  for (int i = 0; i < 4; ++i) {
    noteTex[i].id = 0;
    judgeTex[i].id = 0;
    judgePressedTex[i].id = 0;
  }
  for (int i = 0; i < 5; ++i) judgementTex[i].id = 0;
  for (int i = 0; i < 10; ++i) digitTex[i].id = 0;
  whiteTex.id = 0;
  spriteVbo = spriteVao = spriteProgram = 0;
  rhythmReady = false;
}

bool glRhythmPollTap(int* dirOut, bool* pressOut) {
  if (tapQueue.empty()) return false;
  if (dirOut) *dirOut = tapQueue.front().dir;
  if (pressOut) *pressOut = tapQueue.front().press;
  tapQueue.pop_front();
  return true;
}

bool glRhythmPollReset() {
  bool requested = resetRequested;
  resetRequested = false;
  return requested;
}

bool glPollPassthroughToggle() {
  bool requested = passthroughToggleRequested;
  passthroughToggleRequested = false;
  return requested;
}

bool glPollPauseToggle() {
  bool requested = pauseToggleRequested;
  pauseToggleRequested = false;
  return requested;
}

bool glPollTiltPlaneToggle() {
  bool requested = tiltPlaneToggleRequested;
  tiltPlaneToggleRequested = false;
  return requested;
}

bool glPollFlatGameToggle() {
  bool requested = flatGameToggleRequested;
  flatGameToggleRequested = false;
  return requested;
}

void glCubeToggleFlatGame() { flatGame = !flatGame; }
bool glCubeFlatGame() { return flatGame; }

bool glPollKey(int key) {
  return pressedKeys.erase(key) > 0;
}

void glSetTextInput(bool enabled) {
  if (enabled != textInput) typedText.clear();
  textInput = enabled;
}

std::string glTakeText() {
  std::string text;
  text.swap(typedText);
  return text;
}

void glSetHud(const std::vector<std::string>& lines) {
  if (lines == hudLines) return;
  hudLines = lines;
  hudDirty = true;
}

void glSetInfo(const std::vector<std::string>& lines) {
  if (lines == infoLines) return;
  infoLines = lines;
  infoDirty = true;
}

void glCubeToggleTiltPlane() {
  tiltPlaneEnabled = !tiltPlaneEnabled;
}

bool glCubeTiltPlaneEnabled() {
  return tiltPlaneEnabled;
}

void glRhythmKeyStates(std::array<bool, 4>& out) {
  out = keyHeld;
}

void glCubeSetGame(const reva::RhythmGame* game, const reva::TiltDetector* tilt,
                   const SheetFrame& sheet, double nowSec) {
  gamePtr = game;
  tiltPtr = tilt;
  sheetW_ = sheet.w;
  sheetH_ = sheet.h;
  gameNow = nowSec;
}

void glSetWindowTitle(const std::string& title) {
  if (window) glfwSetWindowTitle(window, title.c_str());
}

void glSetWindowPos(int x, int y) {
  if (window) glfwSetWindowPos(window, x, y);
}

// La fenêtre peut avoir une autre forme que la caméra (baseAspect) : le rendu est alors
// centré avec des bandes noires, sans toucher au traitement.
bool glCubeInit(const CameraParams& cam, cv::Size size) {
  if (!glfwInit()) {
    std::cerr << "Impossible d'initialiser GLFW" << std::endl;
    return false;
  }
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);  // taille libre ; le rendu garde le rapport de la caméra
  baseAspect = size.height > 0 ? (float)size.width / size.height : 4.f / 3.f;
  window = glfwCreateWindow(size.width, size.height, "Reva OpenGL", nullptr, nullptr);
  if (!window) {
    std::cerr << "Impossible de creer la fenetre OpenGL" << std::endl;
    glfwTerminate();
    return false;
  }
  glfwMakeContextCurrent(window);  
  glfwSetKeyCallback(window, rhythmKeyCallback);
  glfwSetCharCallback(window, textCallback);
  glfwSwapInterval(1);  // le rendu suit l'écran, plus la caméra

  glewExperimental = GL_TRUE;
  if (glewInit() != GLEW_OK) {
    std::cerr << "Impossible d'initialiser GLEW" << std::endl;
    return false;
  }

  // Quad unité partagé : feuille (mise à l'échelle par le modèle) et plan de tilt.
  float vertices[] = {
      -0.5f, -0.5f, 0.f,  0.5f, -0.5f, 0.f,  0.5f, 0.5f, 0.f,  -0.5f, 0.5f, 0.f,
  };

  unsigned int indices[] = {
      0, 1, 2,  2, 3, 0,
  };

  glGenVertexArrays(1, &vao);  
  glGenBuffers(1, &vbo);      
  glGenBuffers(1, &ebo);       
  glBindVertexArray(vao);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
  glEnableVertexAttribArray(0);
  glBindVertexArray(0);

  // VBO dynamique pour les 3 axes de la feuille (6 sommets, 3 couleurs).
  glGenVertexArrays(1, &axisVao);
  glGenBuffers(1, &axisVbo);
  glBindVertexArray(axisVao);
  glBindBuffer(GL_ARRAY_BUFFER, axisVbo);
  glBufferData(GL_ARRAY_BUFFER, 6 * 3 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
  glEnableVertexAttribArray(0);
  glBindVertexArray(0);

  GLuint vs = compileShader(GL_VERTEX_SHADER, vertexSrc);
  GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragmentSrc);
  program = glCreateProgram();
  glAttachShader(program, vs);
  glAttachShader(program, fs);
  glLinkProgram(program);
  glDeleteShader(vs);
  glDeleteShader(fs);
  mvpLoc = glGetUniformLocation(program, "uMVP");
  colorLoc = glGetUniformLocation(program, "uColor");
  alphaLoc = glGetUniformLocation(program, "uAlpha");

  glEnable(GL_DEPTH_TEST);          
  proj = projectionFromK(cam.K, size.width, size.height, 10.f, 10000.f);  

  initBackground();
  initArScene();
  initSky();
  return true;
}

bool glSetVrMode(bool enabled) {
  if (enabled && skyTexture == 0) {
    std::cerr << "Mode VR indisponible : skybox non chargee (" << reva::config::SKYBOX_PATH
              << ")" << std::endl;
    return false;
  }
  vrMode = enabled;
  return true;
}

bool glVrMode() { return vrMode; }

void glCubeToggleArScene() { arSceneEnabled = !arSceneEnabled; }
void glCubeSetArScene(bool enabled) { arSceneEnabled = enabled; }
bool glCubeArSceneEnabled() { return arSceneEnabled; }

bool glStartRecording(const std::string& path) {
  if (!window) return false;
  glStopRecording();
  int w, h;
  glfwGetFramebufferSize(window, &w, &h);
  // Redimensionnement : plus grand côté borné, dimensions paires (exigées par les codecs).
  const double s = std::min(1.0, (double)reva::config::RECORD_MAX_SIDE / std::max(w, h));
  recordSize = cv::Size(std::max(2, (int)(w * s) / 2 * 2), std::max(2, (int)(h * s) / 2 * 2));
  std::string ext = path.size() > 4 ? path.substr(path.size() - 4) : "";
  for (char& c : ext) c = (char)std::tolower((unsigned char)c);
  const int fourcc = ext == ".mp4" ? cv::VideoWriter::fourcc('m', 'p', '4', 'v')
                                   : cv::VideoWriter::fourcc('M', 'J', 'P', 'G');
  if (!recorder.open(path, fourcc, reva::config::RECORD_FPS, recordSize)) {
    std::cerr << "Enregistrement impossible : " << path << std::endl;
    return false;
  }
  recordPath = path;
  recordStart = glfwGetTime();
  recordFrames = 0;
  std::cout << "Enregistrement : " << path << " (" << recordSize.width << "x"
            << recordSize.height << " @ " << reva::config::RECORD_FPS << " i/s)" << std::endl;
  return true;
}

void glStopRecording() {
  if (!recorder.isOpened()) return;
  recorder.release();
  std::cout << "Enregistrement termine : " << recordPath << " (" << recordFrames
            << " images, " << recordFrames / reva::config::RECORD_FPS << " s)" << std::endl;
}

bool glIsRecording() { return recorder.isOpened(); }

bool glCubeDraw(bool found, const cv::Mat& rvec, const cv::Mat& tvec) {
  if (!window) return false;
  glfwMakeContextCurrent(window);

  if (found) {
    lastModelView = modelViewFromPose(rvec, tvec);
    hasPose = true;
  }

  int fbW, fbH;
  glfwGetFramebufferSize(window, &fbW, &fbH);  
  glViewport(0, 0, fbW, fbH);
  glClearColor(BACKGROUND.r, BACKGROUND.g, BACKGROUND.b, 1.f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  // Zone de rendu : plus grand rectangle au rapport de la caméra, centré dans la fenêtre.
  int vpX = 0, vpY = 0, vpW = fbW, vpH = fbH;
  if (fbW > 0 && fbH > 0) {
    if ((float)fbW > fbH * baseAspect) {
      vpW = std::max(1, (int)std::lround(fbH * baseAspect));
      vpX = (fbW - vpW) / 2;
    } else {
      vpH = std::max(1, (int)std::lround(fbW / baseAspect));
      vpY = (fbH - vpH) / 2;
    }
  }
  glViewport(vpX, vpY, vpW, vpH);

  // Upload lazy : le contexte OpenGL est courant ici. En mode VR l'image caméra n'est
  // pas affichée : elle sera envoyée au retour du passthrough (bgDirty reste vrai).
  if (bgEnabled && bgDirty && !vrMode) uploadBackground();

  // Fond : skybox en mode VR, sinon image caméra (passthrough). Quad plein écran,
  // dessiné avant la scène 3D, étiré à la taille de la fenêtre.
  if (vrMode) {
    drawSky();
  } else if (bgEnabled && bgTexture != 0) {
    glDisable(GL_DEPTH_TEST);
    glUseProgram(bgProgram);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, bgTexture);
    glUniform1i(bgTextureLoc, 0);
    glBindVertexArray(bgVao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
  }

  if (hasPose) {
    // Feuille : quad unité mis à l'échelle des dimensions courantes (portrait/paysage)
    // et posé à z = -0.5 mm dans le repère feuille.
    // (Le cube OpenGL a été retiré ; le cube 2D de debug reste dans la fenêtre OpenCV.)
    glm::mat4 sheetModel = glm::translate(glm::mat4(1.f), glm::vec3(0.f, 0.f, -0.5f));
    sheetModel = glm::scale(sheetModel, glm::vec3(sheetW_, sheetH_, 1.f));
    glm::mat4 mvp = proj * lastModelView * sheetModel;
    glUseProgram(program);
    glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, glm::value_ptr(mvp));
    glUniform1f(alphaLoc, 1.f);
    glBindVertexArray(vao);
    glUniform3fv(colorLoc, 1, glm::value_ptr(SHEET_COLOR));
    glDrawElements(GL_TRIANGLES, N_SHEET_TRIS, GL_UNSIGNED_INT, (void*)0);
  }

  // Jeu de rythme : dessiné après la feuille, avant le swap.
  if (gamePtr) {
    std::array<bool, 4> held;
    glRhythmKeyStates(held);
    glRhythmDraw(*gamePtr, tiltPtr, gameNow, held);
  }

  // Plan de référence du tilt + axes de la feuille, toujours visibles par-dessus.
  if (hasPose && tiltPlaneEnabled) drawTiltReference();

  // Scène AR de démonstration (cube éclairé, axes, cercles aux coins). Touche C.
  drawArScene();

  drawHud(vpW, vpH);
  drawInfo(vpW, vpH);

  if (mirrorEnabled && rhythmReady) {
    renderMirror(vpW, vpH);
  }
  glViewport(0, 0, fbW, fbH);  // capture, enregistrement et indicateur : fenêtre entière

  static const double captureEvery = std::getenv("REVA_CAPTURE_EVERY")
      ? std::atof(std::getenv("REVA_CAPTURE_EVERY")) : 0.0;
  static double nextCapture = glfwGetTime() + captureEvery;
  if (captureEvery > 0.0 && glfwGetTime() >= nextCapture) {
    nextCapture += captureEvery;
    captureRequested = true;
  }
  if (captureRequested) {
    captureRequested = false;
    saveFramebuffer(fbW, fbH);
  }
  recordFrame(fbW, fbH);
  drawRecordIndicator(fbW, fbH);

  glfwSwapBuffers(window); 
  glfwPollEvents();     

  return !(glfwWindowShouldClose(window) || glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS ||
           quitRequested);
}

void glCubeClose() {
  if (!window) return;
  glfwMakeContextCurrent(window);
  glStopRecording();
  glRhythmClose();
  closeArScene();
  closeSky();
  glDeleteVertexArrays(1, &vao);
  glDeleteBuffers(1, &vbo);
  glDeleteBuffers(1, &ebo);
  glDeleteProgram(program);

  // Ressources du plan de tilt / axes.
  glDeleteVertexArrays(1, &axisVao);
  glDeleteBuffers(1, &axisVbo);

  // Ressources du fond caméra.
  glDeleteVertexArrays(1, &bgVao);
  glDeleteBuffers(1, &bgVbo);
  glDeleteProgram(bgProgram);
  if (bgTexture) glDeleteTextures(1, &bgTexture);
  bgTexture = 0;
  bgTexW = bgTexH = 0;
  bgDirty = false;
  bgPixels.release();

  glfwDestroyWindow(window);
  glfwTerminate();
  window = nullptr;
}
