#ifndef MYARC_WELCOME_LAYOUT_H_
#define MYARC_WELCOME_LAYOUT_H_

#include <algorithm>

namespace myarc::welcome {

struct ColumnLayout {
  int top;
  int mark;
  int mark_gap;
  int headline;
  int choice_gap;
  int button;
  int button_gap;
};

inline ColumnLayout LayoutColumn(int height, int headline, int buttons) {
  height = std::max(0, height);
  buttons = std::clamp(buttons, 1, 3);
  const int fixed = headline + buttons * 42;
  const int flexible = 120 + 28 + 36 + (buttons - 1) * 12;
  // Preserve readable text and buttons, spending spare height on art and gaps.
  const double space = std::clamp(
      static_cast<double>(height - fixed) / flexible, 0.0, 1.0);
  const double text = std::min(1.0, static_cast<double>(height) / fixed);
  ColumnLayout column{0, static_cast<int>(120 * space),
                      static_cast<int>(28 * space),
                      static_cast<int>(headline * text),
                      static_cast<int>(36 * space),
                      static_cast<int>(42 * text),
                      buttons > 1 ? static_cast<int>(12 * space) : 0};
  const int total = column.mark + column.mark_gap + column.headline +
                    column.choice_gap + buttons * column.button +
                    (buttons - 1) * column.button_gap;
  column.top = (height - total) / 2;
  return column;
}

}  // namespace myarc::welcome

#endif  // MYARC_WELCOME_LAYOUT_H_
