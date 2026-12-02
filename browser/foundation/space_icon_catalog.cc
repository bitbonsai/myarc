#include "myarc/space_icon_catalog.h"

#include <algorithm>
#include <array>
#include <utility>

#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_image.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkSamplingOptions.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/gfx/text_constants.h"

namespace myarc {
namespace {

// Draws one emoji centred in a square, filling it. Apple Color Emoji picks a
// bitmap strike by pixel size, so where its glyph sits in the line box, and
// how big it is, changes with the scale. The glyph is drawn at twice the size
// off-screen, then its inked pixels are fitted to the square.
class EmojiImageSource final : public gfx::CanvasImageSource {
 public:
  EmojiImageSource(std::u16string emoji, int size, SkAlpha alpha)
      : gfx::CanvasImageSource(gfx::Size(size, size)),
        emoji_(std::move(emoji)),
        alpha_(alpha) {}

  void Draw(gfx::Canvas* canvas) override {
    const int size = this->size().width();
    const int large = size * 2;
    // Slack on every side so the advance and line box never elide or clip
    // the glyph.
    const int scratch_size = large * 2;
    gfx::Canvas scratch(gfx::Size(scratch_size, scratch_size),
                        canvas->image_scale(), /*is_opaque=*/false);
    const gfx::FontList base;
    scratch.DrawStringRectWithFlags(
        emoji_, base.DeriveWithSizeDelta(large - base.GetFontSize()),
        SK_ColorBLACK, gfx::Rect(scratch_size, scratch_size),
        gfx::Canvas::TEXT_ALIGN_CENTER | gfx::Canvas::NO_ELLIPSIS |
            gfx::Canvas::NO_SUBPIXEL_RENDERING);
    const SkBitmap bitmap = scratch.GetBitmap();
    SkIRect ink = SkIRect::MakeEmpty();
    for (int y = 0; y < bitmap.height(); ++y) {
      for (int x = 0; x < bitmap.width(); ++x) {
        if (SkColorGetA(bitmap.getColor(x, y))) {
          ink.join(SkIRect::MakeXYWH(x, y, 1, 1));
        }
      }
    }
    if (ink.isEmpty()) {
      return;
    }
    gfx::ScopedCanvas scoped(canvas);
    const float side = size * canvas->UndoDeviceScaleFactor();
    const float fit = side / std::max(ink.width(), ink.height());
    const float width = ink.width() * fit;
    const float height = ink.height() * fit;
    cc::PaintFlags flags;
    flags.setAlphaf(alpha_ / 255.0f);
    canvas->sk_canvas()->drawImageRect(
        cc::PaintImage::CreateFromBitmap(bitmap), SkRect::Make(ink),
        SkRect::MakeXYWH((side - width) / 2, (side - height) / 2, width,
                         height),
        SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear),
        &flags, SkCanvas::kStrict_SrcRectConstraint);
  }

 private:
  const std::u16string emoji_;
  const SkAlpha alpha_;
};

// Whether `a` and `b` are the same emoji, ignoring U+FE0F, the emoji
// presentation selector that keyboards and imports add or drop.
bool SameEmoji(std::string_view a, std::string_view b) {
  constexpr std::string_view kSelector = "\xEF\xB8\x8F";
  size_t i = 0;
  size_t j = 0;
  while (true) {
    if (a.substr(i).starts_with(kSelector)) {
      i += kSelector.size();
    } else if (b.substr(j).starts_with(kSelector)) {
      j += kSelector.size();
    } else if (i == a.size() || j == b.size()) {
      return i == a.size() && j == b.size();
    } else if (a[i++] != b[j++]) {
      return false;
    }
  }
}

}  // namespace

std::u16string_view EmojiCategoryName(EmojiCategory category) {
  static constexpr std::array<std::u16string_view, kEmojiCategoryCount> kNames =
      {u"Smileys & People", u"Animals & Nature", u"Food & Drink", u"Activity",
       u"Travel & Places",  u"Objects",          u"Symbols",      u"Flags"};
  return kNames[static_cast<size_t>(category)];
}

const EmojiEntry* FindBundledEmoji(std::string_view emoji) {
  if (emoji.empty()) {
    return nullptr;
  }
  for (const EmojiEntry& entry : BundledEmoji()) {
    if (SameEmoji(emoji, entry.emoji)) {
      return &entry;
    }
  }
  return nullptr;
}

const NamedSpaceIcon* FindBundledSpaceIcon(std::string_view name) {
  for (const NamedSpaceIcon& icon : BundledSpaceIcons()) {
    if (name == icon.name) {
      return &icon;
    }
  }
  return nullptr;
}

bool IsBundledSpaceIcon(const SpaceIconChoice& choice) {
  switch (choice.kind) {
    case SpaceIconChoice::Kind::kNone:
      return choice.value.empty();
    case SpaceIconChoice::Kind::kEmoji:
      return FindBundledEmoji(choice.value);
    case SpaceIconChoice::Kind::kNamed:
      return FindBundledSpaceIcon(choice.value);
  }
  return false;
}

bool MatchesQuery(std::string_view keywords, std::string_view query) {
  for (std::string_view word : base::SplitStringPiece(
           query, " ", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (keywords.find(word) == std::string_view::npos) {
      return false;
    }
  }
  return true;
}

ui::ImageModel SpaceIconImage(const SpaceIconChoice& choice,
                              SkColor color,
                              int size,
                              SkAlpha alpha) {
  switch (choice.kind) {
    case SpaceIconChoice::Kind::kNone:
      return {};
    case SpaceIconChoice::Kind::kEmoji: {
      const EmojiEntry* entry = FindBundledEmoji(choice.value);
      if (!entry) {
        return {};
      }
      return ui::ImageModel::FromImageSkia(
          gfx::CanvasImageSource::MakeImageSkia<EmojiImageSource>(
              base::UTF8ToUTF16(entry->emoji), size, alpha));
    }
    case SpaceIconChoice::Kind::kNamed:
      if (const NamedSpaceIcon* icon = FindBundledSpaceIcon(choice.value)) {
        return ui::ImageModel::FromVectorIcon(*icon->icon, color, size);
      }
      return {};
  }
  return {};
}

}  // namespace myarc
