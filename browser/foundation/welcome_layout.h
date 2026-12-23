#ifndef MYARC_WELCOME_LAYOUT_H_
#define MYARC_WELCOME_LAYOUT_H_

#include <algorithm>

namespace myarc::welcome {

// The welcome's centred stack: the logo, the headline, then the choice (the
// cards and Let's go) as one block.
struct ColumnLayout {
  int top;
  int mark;
  int mark_gap;
  int headline;
  int choice_gap;
  int choice;
};

inline constexpr int kColumnMark = 112;
inline constexpr int kColumnMarkGap = 16;
inline constexpr int kColumnChoiceGap = 32;

inline ColumnLayout LayoutColumn(int height, int headline, int choice) {
  height = std::max(0, height);
  headline = std::max(0, headline);
  choice = std::max(0, choice);
  const int fixed = headline + choice;
  const int flexible = kColumnMark + kColumnMarkGap + kColumnChoiceGap;
  // Preserve readable text and buttons, spending spare height on art and gaps.
  const double space = std::clamp(
      static_cast<double>(height - fixed) / flexible, 0.0, 1.0);
  const double text =
      fixed ? std::min(1.0, static_cast<double>(height) / fixed) : 1.0;
  ColumnLayout column{0,
                      static_cast<int>(kColumnMark * space),
                      static_cast<int>(kColumnMarkGap * space),
                      static_cast<int>(headline * text),
                      static_cast<int>(kColumnChoiceGap * space),
                      static_cast<int>(choice * text)};
  const int total = column.mark + column.mark_gap + column.headline +
                    column.choice_gap + column.choice;
  column.top = (height - total) / 2;
  return column;
}

}  // namespace myarc::welcome

#endif  // MYARC_WELCOME_LAYOUT_H_
