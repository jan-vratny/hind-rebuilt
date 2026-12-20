#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "net/mirror.hpp"

// A flight recorded for watching again: the network game's start and its snapshots (Mirror, as
// the gunner's game gets them) with the time of each, written by the pilot's game as it flies.
// Played back, a game shows them as the gunner's shows the pilot's flight.
//
// The file: "HINDRPL\n", u32 format, f64 length in seconds (filled in when it is closed), i64 Unix
// time of the flight, the pilot's name, the zone, the mission's file name and title, the StartInfo
// (u32 length, bytes), then the records: f64 time, u8 kind, u32 length, bytes. A key snapshot
// carries every unit (Mirror::reset before it), ten seconds apart: seeking starts from one.
// The other snapshots are kept as their difference from the one before (XOR, runs of zeros
// counted), which is mostly zeros 30 times a second; a key snapshot as its difference from
// nothing (its own runs of zeros).
namespace net {

constexpr uint32_t kReplayFormat = 1;
// Seconds between key snapshots, and snapshots a second.
constexpr double kReplayKeyEvery = 10.0, kReplayRate = 30.0;

// What happened at a moment, for the timeline's marks.
enum class ReplayMark : uint8_t { Hit = 1, Kill = 2, Launch = 3, Landing = 4, Crash = 5 };

struct ReplayInfo {
  uint32_t format = 0;
  double length = 0.0;
  int64_t date = 0;
  std::string pilot, zone, mission, title;
};

class ReplayWriter {
public:
  ~ReplayWriter() { close(); }
  // A new file (an old one of the name is replaced); false when it cannot be written.
  bool open(const std::string& path, const ReplayInfo& info, const StartInfo& start);
  bool active() const { return file_ != nullptr; }
  const std::string& path() const { return path_; }
  double length() const { return last_; }
  // The game's state at `time` (seconds from the start): a key snapshot when one is due.
  void snapshot(double time, const World& world, const Frame& frame, const Events& events);
  void mark(double time, ReplayMark kind);
  // Fills in the length and closes the file.
  void close();

private:
  void record(double time, uint8_t kind, const std::vector<uint8_t>& bytes);
  std::FILE* file_ = nullptr;
  std::string path_;
  Mirror mirror_;
  std::vector<uint8_t> prev_;
  double lastKey_ = -1e9, last_ = 0.0;
  long lengthAt_ = 0;
  uint32_t generation_ = 0;
};

class ReplayReader {
public:
  // The whole file into memory; false (and why) when it is not a replay this game can show.
  bool open(const std::string& path, std::string& error);
  // Only the header, for the lists (the length scanned for when the file was not closed).
  static bool readInfo(const std::string& path, ReplayInfo& info);
  const ReplayInfo& info() const { return info_; }
  const StartInfo& start() const { return start_; }
  double length() const { return info_.length; }
  const std::vector<std::pair<double, ReplayMark>>& marks() const { return marks_; }

  // Back to the key snapshot at or before `time`: the next ones read are from there.
  void seek(double time);
  // The next snapshot recorded at or before `time`, and its time.
  bool next(double time, std::vector<uint8_t>& bytes, double& at);

private:
  struct Entry {
    double time;
    uint8_t kind;
    size_t offset, size;
  };
  ReplayInfo info_;
  StartInfo start_;
  std::vector<uint8_t> data_;
  std::vector<Entry> entries_;  // the snapshots
  std::vector<size_t> keys_;    // their indices that are key snapshots
  std::vector<std::pair<double, ReplayMark>> marks_;
  size_t cursor_ = 0;
  std::vector<uint8_t> prev_;
};

}  // namespace net
