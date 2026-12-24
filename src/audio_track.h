#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "song_stream.h"

namespace som {

struct AudioFormat {
  int rate = 0, channels = 0;
  uint32_t mask = 0; // which speakers, as Windows numbers them
  bool operator==(const AudioFormat&) const = default;
};

// Some decoded sound, and where in the song it starts.
struct AudioChunk {
  AudioFormat format;
  double time = 0;
  std::vector<float> samples; // interleaved
  int Frames() const { return format.channels ? (int)(samples.size() / format.channels) : 0; }
  double Seconds() const { return format.rate ? (double)Frames() / format.rate : 0; }
};

// One frame's place in a FLAC or MP3 file.
struct FramePlace { uint64_t at = 0; double time = 0; };

// Finding a moment in a FLAC file. Windows' own reader guesses from the file's size, and lands seconds
// away in a song with a quiet passage; every FLAC frame says which sample it starts at, so the right one
// can be found by looking at a few.
class FlacIndex {
public:
  // Reads the headers. Empty when it isn't a FLAC file, or its server failed.
  static std::optional<FlacIndex> Open(SongStream& stream, uint64_t at);
  double Duration() const { return rate_ ? (double)samples_ / rate_ : 0; }
  // The last frame that starts at or before `seconds`, or a little earlier.
  std::optional<FramePlace> Find(SongStream& stream, double seconds) const;
  // A FLAC header for the part of the file from `place` on.
  std::string HeaderFrom(const FramePlace& place) const;

  struct Frame { uint64_t sample = 0; int size = 0; }; // of a header at the start of `data`
  std::optional<Frame> ParseFrame(const uint8_t* data, size_t size) const;

private:
  std::string info_; // STREAMINFO, 34 bytes
  uint64_t first_ = 0, samples_ = 0;
  int rate_ = 0, blockSize_ = 0; // blockSize_: when they are all the same
  std::vector<std::pair<uint64_t, uint64_t>> points_; // the file's own seek table: sample, offset
};

// The same for MP3, whose frames don't say where they are. Every frame of a constant bitrate is as long,
// so it can be worked out; otherwise frames are counted as far as the file has arrived, and past that
// the file's own table of contents is used.
class Mp3Index {
public:
  static std::optional<Mp3Index> Open(SongStream& stream, uint64_t at);
  double Duration() const { return duration_; }
  std::optional<FramePlace> Find(SongStream& stream, double seconds);

  struct Frame { int bytes = 0, samples = 0, rate = 0, bitrate = 0, channels = 0, side = 0; bool operator==(const Frame&) const = default; };
  static std::optional<Frame> ParseFrame(const uint8_t* data, size_t size);

private:
  std::optional<uint64_t> Resync(SongStream& stream, uint64_t at) const; // the next frame's offset
  Frame first_;
  uint64_t start_ = 0;       // the first frame with sound
  std::optional<uint64_t> length_; // of the frames
  double duration_ = 0;
  bool constant_ = true;
  double frameBytes_ = 0;    // on average, for a constant bitrate
  std::vector<uint8_t> contents_; // the table: 100 places, in 256ths of the file
  std::vector<uint64_t> counted_; // where every 32nd frame starts
  uint64_t countedTo_ = 0, countedFrames_ = 0;
};

// A song being decoded by Media Foundation, from any point of it.
class AudioTrack {
public:
  enum class Got { Chunk, End, Failed };

  // Waits for the server. Empty when the file can't be played, or it was interrupted or never arrived.
  static std::unique_ptr<AudioTrack> Open(std::shared_ptr<SongStream> stream);
  virtual ~AudioTrack() = default;
  virtual double Duration() const = 0; // 0 when the file doesn't say
  virtual bool Seek(double seconds) = 0; // the next chunk starts there
  virtual Got Read(AudioChunk& out) = 0;

  // Windows' "N" editions come without Media Foundation until it's added.
  static bool Available();
};

} // namespace som
