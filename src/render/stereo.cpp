#include "render/stereo.hpp"

#include <algorithm>

#include <SDL.h>

#include "render/shaders.hpp"

namespace render {

Stereo::~Stereo() {
  release();
  if (vao_) glDeleteVertexArrays(1, &vao_);
}

Stereo::Mode Stereo::parse(const std::string& s) {
  return s == "sbs" ? Mode::SideBySide : s == "tab" ? Mode::TopAndBottom : Mode::Off;
}

const char* Stereo::name(Mode m) { return m == Mode::SideBySide ? "sbs" : m == Mode::TopAndBottom ? "tab" : "off"; }

void Stereo::release() {
  if (drawn_) glDeleteFramebuffers(1, &drawn_), glDeleteRenderbuffers(2, drawnRb_);
  if (eye_[0]) glDeleteFramebuffers(2, eye_), glDeleteTextures(2, tex_);
  drawn_ = eye_[0] = eye_[1] = 0;
}

void Stereo::allocate(int w, int h) {
  if (drawn_ && w == w_ && h == h_) return;
  release();
  w_ = w, h_ = h;
  glGenFramebuffers(1, &drawn_);
  glGenRenderbuffers(2, drawnRb_);
  glBindFramebuffer(GL_FRAMEBUFFER, drawn_);
  glBindRenderbuffer(GL_RENDERBUFFER, drawnRb_[0]);
  glRenderbufferStorageMultisample(GL_RENDERBUFFER, std::max(samples, 0), GL_RGBA8, w, h);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, drawnRb_[0]);
  glBindRenderbuffer(GL_RENDERBUFFER, drawnRb_[1]);
  glRenderbufferStorageMultisample(GL_RENDERBUFFER, std::max(samples, 0), GL_DEPTH24_STENCIL8, w, h);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, drawnRb_[1]);
  glGenFramebuffers(2, eye_);
  glGenTextures(2, tex_);
  for (int i = 0; i < 2; ++i) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_[i]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, eye_[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_[i], 0);
  }
}

// What has been drawn, its samples averaged, into its eye's texture.
void Stereo::resolve() {
  if (!pending_) return;
  pending_ = false;
  glBindFramebuffer(GL_READ_FRAMEBUFFER, drawn_);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, eye_[current_]);
  glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

void Stereo::begin(int eye, int w, int h) {
  if (!on() || w <= 0 || h <= 0) return;
  resolve();
  allocate(w, h);
  current_ = eye, pending_ = true;
  glBindFramebuffer(GL_FRAMEBUFFER, drawn_);
  glViewport(0, 0, w, h);
}

void Stereo::present(GLuint target, int w, int h, bool flat, glm::vec2 cursor) {
  if (!on() || !drawn_) return;
  resolve();
  if (!built_) {
    built_ = true;
    ok_ = prog_.build("stereo", shaders::kSkyVS, shaders::kStereoFS);
    glGenVertexArrays(1, &vao_);
  }
  SDL_ShowCursor(SDL_DISABLE);
  glBindFramebuffer(GL_FRAMEBUFFER, target);
  if (!ok_) return;
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  prog_.use();
  glActiveTexture(GL_TEXTURE0);
  glUniform1i(prog_.loc("uImage"), 0);
  glUniform2f(prog_.loc("uSize"), float(w), float(h));
  glUniform2f(prog_.loc("uCursor"), cursor.x, cursor.y);
  prog_.set("uCursorSize", std::max(1.0f, float(h) / 720.0f));
  glBindVertexArray(vao_);
  for (int half = 0; half < 2; ++half) {  // the left one, the top one first
    const int eye = flat ? 0 : swapped ? 1 - half : half;
    if (mode == Mode::SideBySide) glViewport(half ? w / 2 : 0, 0, half ? w - w / 2 : w / 2, h);
    else glViewport(0, half ? 0 : h / 2, w, half ? h / 2 : h - h / 2);
    glBindTexture(GL_TEXTURE_2D, tex_[eye]);
    glDrawArrays(GL_TRIANGLES, 0, 3);
  }
  glViewport(0, 0, w, h);
  glEnable(GL_DEPTH_TEST);
}

glm::mat4 Stereo::view(const glm::mat4& centre, const glm::mat4& proj, int eye, float screen) const {
  if (!on()) return centre;
  // The eyes as far apart as makes infinity `depth` apart: that part of the screen plane's width.
  const float width = 2.0f * screen / proj[0][0], apart = depth * 0.01f * width;
  glm::mat4 v = centre;
  // (Moved in the view's own axes: before everything else.)
  for (int c = 0; c < 4; ++c) v[c][0] -= side(eye) * 0.5f * apart * v[c][3];
  return v;
}

glm::mat4 Stereo::projection(glm::mat4 proj, int eye) const {
  if (on()) proj[2][0] -= side(eye) * depth * 0.01f;
  return proj;
}

}  // namespace render
