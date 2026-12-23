#ifndef MYARC_IMPORT_PICKER_H_
#define MYARC_IMPORT_PICKER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "myarc/arc_import.h"
#include "myarc/bridge.rs.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/animation/animation_delegate.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/view.h"

class Profile;

namespace views {
class Label;
class LabelButton;
}  // namespace views

namespace myarc {

// The unified import picker, shared by the welcome, Settings > Advanced and
// File > Import from Another Browser…. A single column lists the browsers
// DetectImportBrowsers() found, each with what its bookmarks hold, then a
// divider and HTML Bookmarks…. One step at a time: choosing a browser
// collapses the other rows, so it stays as a selected header with Change ▾,
// and the preview with Import from <Browser> opens under it. The header, or
// Esc, expands the list again. Each change eases on myarc.dev's curve in
// 280 ms, and is immediate under Reduce Motion. Dark surfaces only. UI
// sequence only.
class ImportPicker : public views::View, public gfx::AnimationDelegate {
  METADATA_HEADER(ImportPicker, views::View)

 public:
  using ImportCallback =
      base::RepeatingCallback<void(foundation::BrowserImportKind kind,
                                   const std::u16string& name)>;

  // `import` runs for the preview's Import button, `back` for ← Back.
  // `fixed_height` keeps the picker as tall as its tallest step, for a
  // dialog that doesn't resize while it animates; `resized` runs when that
  // height changes, once the browsers are found.
  ImportPicker(ImportCallback import,
               base::RepeatingClosure back,
               bool fixed_height = false,
               base::RepeatingClosure resized = base::RepeatingClosure());
  ImportPicker(const ImportPicker&) = delete;
  ImportPicker& operator=(const ImportPicker&) = delete;
  ~ImportPicker() override;

  // Esc: expands the list when a browser is chosen, otherwise runs `back`.
  void HandleEscape();
  // Back to the full list, with no browser chosen and no animation. Looks
  // for browsers the first time; a dialog's picker looks at once.
  void Reset();
  // Puts focus on the chosen step's main control.
  void FocusFirst();

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void Layout(PassKey) override;
  void OnPaint(gfx::Canvas* canvas) override;
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;

  // gfx::AnimationDelegate:
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;

 private:
  class Row;
  class Fold;
  class Preview;

  // Reads what each browser holds, once; nothing is read before.
  void Detect();
  void OnDetected(std::vector<ImportBrowser> browsers);
  void Choose(size_t index);
  void Unchoose();
  void ApplyProgress(double value);
  int ContentHeight(double value) const;

  const ImportCallback import_;
  const base::RepeatingClosure back_;
  const bool fixed_height_;
  const base::RepeatingClosure resized_;
  std::vector<ImportBrowser> browsers_;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> subtitle_ = nullptr;
  raw_ptr<views::LabelButton> back_button_ = nullptr;
  raw_ptr<views::Label> searching_ = nullptr;
  // One fold per browser, then the divider's fold, then HTML Bookmarks'.
  std::vector<raw_ptr<Fold>> folds_;
  std::vector<raw_ptr<Row>> rows_;
  raw_ptr<Fold> divider_ = nullptr;
  raw_ptr<Fold> preview_fold_ = nullptr;
  raw_ptr<Preview> preview_ = nullptr;
  std::optional<size_t> chosen_;
  bool detecting_ = false;
  gfx::SlideAnimation slide_{this};
  base::WeakPtrFactory<ImportPicker> weak_factory_{this};
};

// Settings > Advanced and File > Import from Another Browser…: the picker in
// a modal sheet over `parent`. Its Import button closes the sheet and runs
// ImportFromBrowser() for `profile`.
void ShowImportPicker(Profile& profile, gfx::NativeWindow parent);

}  // namespace myarc

#endif  // MYARC_IMPORT_PICKER_H_
