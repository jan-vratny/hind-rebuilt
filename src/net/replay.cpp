#include "net/replay.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

namespace net {

namespace {

constexpr char kMagic[8] = {'H', 'I', 'N', 'D', 'R', 'P', 'L', '\n'};
enum Kind : uint8_t { kSnapshot = 1, kKey = 2, kMark = 3 };

// A snapshot as its difference from the one before: its length, then runs (a byte with the top
// bit set: that many zeros, 1..128; else that many bytes follow, 1..128) of the XOR of the two.
std::vector<uint8_t> diff(const std::vector<uint8_t>& prev, const std::vector<uint8_t>& cur) {
  std::vector<uint8_t> out(4);
  const uint32_t n = uint32_t(cur.size());
  std::memcpy(out.data(), &n, 4);
  size_t i = 0;
  const auto x = [&](size_t k) { return uint8_t(cur[k] ^ (k < prev.size() ? prev[k] : 0)); };
  while (i < cur.size()) {
    size_t run = 0;
    while (i + run < cur.size() && run < 128 && x(i + run) == 0) ++run;
    if (run > 0) {
      out.push_back(uint8_t(0x80 | (run - 1)));
      i += run;
      continue;
    }
    size_t lit = 0;
    // Bytes until two zeros in a row (one zero alone is cheaper kept among them).
    while (i + lit < cur.size() && lit < 128 && !(x(i + lit) == 0 && i + lit + 1 < cur.size() && x(i + lit + 1) == 0)) ++lit;
    out.push_back(uint8_t(lit - 1));
    for (size_t k = 0; k < lit; ++k) out.push_back(x(i + k));
    i += lit;
  }
  return out;
}

bool undiff(const std::vector<uint8_t>& prev, const uint8_t* p, size_t size, std::vector<uint8_t>& cur) {
  if (size < 4) return false;
  uint32_t n;
  std::memcpy(&n, p, 4);
  if (n > (64u << 20)) return false;
  cur.assign(n, 0);
  std::memcpy(cur.data(), prev.data(), std::min<size_t>(n, prev.size()));
  size_t i = 0, k = 4;
  while (k < size) {
    const uint8_t h = p[k++];
    const size_t len = size_t(h & 0x7F) + 1;
    if (i + len > n) return false;
    if (!(h & 0x80)) {
      if (k + len > size) return false;
      for (size_t j = 0; j < len; ++j) cur[i + j] ^= p[k + j];
      k += len;
    }
    i += len;
  }
  return i == n;
}

void writeHeader(Writer& w, const ReplayInfo& info) {
  for (char c : kMagic) w.pod(c);
  w.pod(kReplayFormat), w.pod(info.length), w.pod(info.date);
  w.str(info.pilot), w.str(info.zone), w.str(info.mission), w.str(info.title);
}

bool readHeader(Reader& r, ReplayInfo& info) {
  char magic[8];
  for (char& c : magic) r.pod(c);
  if (!r.ok() || std::memcmp(magic, kMagic, 8) != 0) return false;
  r.pod(info.format), r.pod(info.length), r.pod(info.date);
  r.str(info.pilot), r.str(info.zone), r.str(info.mission), r.str(info.title);
  return r.ok();
}

}  // namespace

bool ReplayWriter::open(const std::string& path, const ReplayInfo& info, const StartInfo& start) {
  close();
  file_ = std::fopen(path.c_str(), "wb");
  if (!file_) return false;
  path_ = path;
  Writer w;
  writeHeader(w, info);
  lengthAt_ = long(sizeof kMagic + sizeof(uint32_t));
  Writer s;
  start.write(s);
  w.vec(s.bytes);
  std::fwrite(w.bytes.data(), 1, w.bytes.size(), file_);
  generation_ = start.generation;
  mirror_.reset();
  prev_.clear();
  lastKey_ = -1e9, last_ = 0.0;
  return true;
}

void ReplayWriter::record(double time, uint8_t kind, const std::vector<uint8_t>& bytes) {
  Writer w;
  w.pod(time), w.pod(kind), w.pod(uint32_t(bytes.size()));
  std::fwrite(w.bytes.data(), 1, w.bytes.size(), file_);
  std::fwrite(bytes.data(), 1, bytes.size(), file_);
  if (std::ferror(file_)) {
    std::fprintf(stderr, "Replay: cannot write %s, recording stopped\n", path_.c_str());
    std::fclose(file_);
    file_ = nullptr;
  }
}

void ReplayWriter::snapshot(double time, const World& world, const Frame& frame, const Events& events) {
  if (!file_) return;
  const bool key = time - lastKey_ >= kReplayKeyEvery || time < lastKey_;
  if (key) mirror_.reset(), lastKey_ = time;
  Writer w;
  mirror_.write(w, generation_, world, frame, events);
  last_ = std::max(last_, time);
  record(time, key ? kKey : kSnapshot, diff(key ? std::vector<uint8_t>() : prev_, w.bytes));
  prev_ = std::move(w.bytes);
}

void ReplayWriter::mark(double time, ReplayMark kind) {
  if (file_) record(time, kMark, {uint8_t(kind)});
}

void ReplayWriter::close() {
  if (!file_) return;
  std::fseek(file_, lengthAt_, SEEK_SET);
  std::fwrite(&last_, sizeof last_, 1, file_);
  std::fclose(file_);
  file_ = nullptr;
}

bool ReplayReader::open(const std::string& path, std::string& error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return error = "cannot be read", false;
  data_.assign(std::istreambuf_iterator<char>(in), {});
  Reader r(data_);
  if (!readHeader(r, info_)) return error = "not a replay", false;
  if (info_.format != kReplayFormat) return error = "recorded by another version", false;
  std::vector<uint8_t> st;
  r.vec(st);
  Reader sr(st);
  if (!r.ok() || !start_.read(sr)) return error = "damaged", false;
  // The records (the file's tail may be cut off: a flight the game left unfinished).
  entries_.clear(), keys_.clear(), marks_.clear();
  size_t pos = data_.size() - r.left();
  double last = 0.0;
  while (pos + 13 <= data_.size()) {
    double time;
    uint8_t kind;
    uint32_t size;
    std::memcpy(&time, &data_[pos], 8);
    kind = data_[pos + 8];
    std::memcpy(&size, &data_[pos + 9], 4);
    pos += 13;
    if (size > data_.size() - pos) break;
    if (kind == kMark && size == 1) marks_.push_back({time, ReplayMark(data_[pos])});
    else if (kind == kKey || kind == kSnapshot) {
      if (kind == kKey) keys_.push_back(entries_.size());
      if (!keys_.empty()) entries_.push_back({time, kind, pos, size});
    }
    last = std::max(last, time);
    pos += size;
  }
  if (keys_.empty()) return error = "empty", false;
  if (info_.length <= 0.0) info_.length = last;
  cursor_ = 0;
  prev_.clear();
  return true;
}

bool ReplayReader::readInfo(const std::string& path, ReplayInfo& info) {
  std::ifstream in(path, std::ios::binary);
  std::vector<uint8_t> head(4096);
  in.read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size()));
  head.resize(size_t(in.gcount()));
  Reader r(head);
  if (!readHeader(r, info)) return false;
  if (info.length <= 0.0 && info.format == kReplayFormat) {
    ReplayReader full;
    std::string error;
    if (full.open(path, error)) info.length = full.length();
  }
  return true;
}

void ReplayReader::seek(double time) {
  size_t k = keys_.front();
  for (size_t i : keys_)
    if (entries_[i].time <= time) k = i;
  cursor_ = k;
  prev_.clear();
}

bool ReplayReader::next(double time, std::vector<uint8_t>& bytes, double& at) {
  while (cursor_ < entries_.size() && entries_[cursor_].time <= time) {
    const Entry& e = entries_[cursor_++];
    // A key snapshot is its difference from nothing; the others need the one before.
    if (e.kind == kKey ? !undiff({}, &data_[e.offset], e.size, bytes) : prev_.empty() || !undiff(prev_, &data_[e.offset], e.size, bytes)) continue;
    prev_ = bytes;
    at = e.time;
    return true;
  }
  return false;
}

}  // namespace net
