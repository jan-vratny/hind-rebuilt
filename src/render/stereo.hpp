#pragma once
#include <string>

#include <glm/glm.hpp>

#include "render/gl.hpp"

namespace render {

// The picture for a 3D television: each eye's drawn into a frame buffer of its own as large as
// the window (so that the HUD, the menus and the mouse keep their coordinates), then both squeezed
// into the halves of an ordinary picture, side by side (SBS) or one over the other (TAB), which the
// television, switched to that 3D format, takes apart again. Off, all goes straight to the window.
class Stereo {
public:
  enum class Mode { Off, SideBySide, TopAndBottom };
  static constexpr float kMaxDepth = 5.0f;

  Stereo() = default;
  Stereo(const Stereo&) = delete;
  Stereo& operator=(const Stereo&) = delete;
  ~Stereo();

  Mode mode = Mode::Off;
  // How far apart the eyes' pictures of what is infinitely far are, % of the picture's width.
  float depth = 2.5f;
  bool swapped = false;  // the left eye's picture in the right (bottom) half
  int samples = 4;       // antialiasing

  static Mode parse(const std::string& s);  // "off", "sbs", "tab"
  static const char* name(Mode m);

  bool on() const { return mode != Mode::Off; }
  int eyes() const { return on() ? 2 : 1; }
  // Drawing goes to the eye's picture from now on (0 left, 1 right). Off: nothing changes.
  void begin(int eye, int w, int h);
  // The eyes' pictures into `target`; `flat`: the one drawn (eye 0) for both. `cursor`: where the
  // mouse is (pixels, y down), drawn in both halves; negative: nowhere. Off: nothing.
  void present(GLuint target, int w, int h, bool flat, glm::vec2 cursor = glm::vec2(-1.0f));

  // The eye's part of the matrices. The screen's plane lies `screen` metres before the eyes: what
  // is nearer comes out of the television, what is further lies behind it, at infinity `depth`
  // apart. `proj` is any symmetric perspective (for its field of view).
  glm::mat4 view(const glm::mat4& centre, const glm::mat4& proj, int eye, float screen) const;
  glm::mat4 projection(glm::mat4 proj, int eye) const;
  // How far aside (pixels, + right) this eye sees what is infinitely far straight ahead.
  float infinity(int eye, int w) const { return side(eye) * depth * 0.01f * float(w) * 0.5f; }

private:
  float side(int eye) const { return !on() ? 0.0f : eye ? 1.0f : -1.0f; }
  void allocate(int w, int h);
  void release();
  GLuint drawn_ = 0, drawnRb_[2] = {0, 0};      // multisampled, shared by the eyes
  GLuint eye_[2] = {0, 0}, tex_[2] = {0, 0};    // resolved
  GLuint vao_ = 0;
  Program prog_;
  int w_ = 0, h_ = 0, current_ = 0;
  bool built_ = false, ok_ = false;
  void resolve();
  bool pending_ = false;
};

}  // namespace render
