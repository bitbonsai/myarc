#ifndef MYARC_MINI_PLAYER_PLAYBACK_H_
#define MYARC_MINI_PLAYER_PLAYBACK_H_

#include <cstdint>
#include <utility>

namespace myarc {

// Only a new playback edge clears dismissal. Chromium can drop audio focus
// on tab mute while the underlying player continues to run.
struct MiniPlayerPlayback {
  uint64_t started = 0;
  bool playing = false;
  bool dismissed = false;

  void Update(bool playing_now,
              bool controllable,
              bool muted,
              uint64_t& sequence) {
    if (playing_now && controllable && !playing) {
      started = ++sequence;
      dismissed = false;
    }
    if (controllable || !muted) {
      playing = playing_now && controllable;
    }
    if (!controllable && !muted) {
      started = 0;
    }
  }

  std::pair<bool, uint64_t> Rank(bool foreground) const {
    if (foreground || dismissed || !started) {
      return {};
    }
    return {playing, started};
  }
};

}  // namespace myarc

#endif  // MYARC_MINI_PLAYER_PLAYBACK_H_
