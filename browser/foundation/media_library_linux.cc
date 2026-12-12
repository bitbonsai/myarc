// Linux side of the media helpers that macOS implements in
// media_library_mac.mm. The API keeps its `_mac` header name because both
// platforms share it; only the bodies are platform specific.
//
// Decoding is Skia's image codec: PNG, JPEG and WebP, named explicitly in
// DecodeImage. There is no video poster frame here — Linux thumbnails and
// previews of videos stay empty, which the caller already treats as
// "no preview".

#include "myarc/media_library_mac.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/path_service.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/platform_util.h"
#include "chrome/common/chrome_paths.h"
#include "myarc/media_library_service.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/codec/SkCodec.h"
#include "third_party/skia/include/codec/SkEncodedOrigin.h"
#include "third_party/skia/include/codec/SkJpegDecoder.h"
#include "third_party/skia/include/codec/SkPixmapUtils.h"
#include "third_party/skia/include/codec/SkPngRustDecoder.h"
#include "third_party/skia/include/codec/SkWebpDecoder.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"

namespace myarc {
namespace {

// Caps decoded raster allocation (~100 MB RGBA) so a small compressed image
// cannot exhaust browser memory before resizing.
constexpr int64_t kMaxDecodedMediaPixels = 25'000'000;

// Decodes `path` and scales it so its longest side is at most `max_px`.
// Returns an empty image when the file can't be read or decoded, is a video,
// or exceeds the byte or decoded pixel limits.
gfx::ImageSkia DecodeImage(const base::FilePath& path, int max_px) {
  if (max_px <= 0) {
    return gfx::ImageSkia();
  }
  bool is_video = false;
  if (!IsAllowedMediaExtension(path, &is_video) || is_video) {
    return gfx::ImageSkia();
  }
  std::string data;
  if (!base::ReadFileToStringWithMaxSize(path, &data, kMaxMediaPreviewBytes) ||
      data.empty()) {
    return gfx::ImageSkia();
  }
  // Chromium's Skia build compiles the codecs but registers no decoders
  // (SK_DISABLE_LEGACY_INIT_DECODERS) and startup only registers PNG, so
  // SkCodec::MakeFromData with the global list decodes PNG and nothing else.
  // Name the decoders here instead of mutating that list from a pool thread,
  // which would race with any concurrent decode.
  constexpr SkCodecs::Decoder kDecoders[] = {
      SkPngRustDecoder::Decoder(),
      SkJpegDecoder::Decoder(),
      SkWebpDecoder::Decoder(),
  };
  // `data` outlives `codec`, so MakeWithoutCopy avoids doubling memory use.
  std::unique_ptr<SkCodec> codec = SkCodec::MakeFromData(
      SkData::MakeWithoutCopy(data.data(), data.size()), kDecoders);
  if (!codec) {
    return gfx::ImageSkia();
  }
  const SkImageInfo source = codec->getInfo();
  if (source.width() <= 0 || source.height() <= 0) {
    return gfx::ImageSkia();
  }
  const int longest = std::max(source.width(), source.height());
  SkISize dimensions = source.dimensions();
  if (longest > max_px) {
    dimensions = codec->getScaledDimensions(static_cast<float>(max_px) /
                                            static_cast<float>(longest));
  }
  if (dimensions.width() <= 0 || dimensions.height() <= 0 ||
      static_cast<int64_t>(dimensions.width()) * dimensions.height() >
          kMaxDecodedMediaPixels) {
    return gfx::ImageSkia();
  }
  const SkImageInfo target =
      SkImageInfo::MakeN32Premul(dimensions.width(), dimensions.height());
  SkBitmap bitmap;
  if (!bitmap.tryAllocPixels(target)) {
    return gfx::ImageSkia();
  }
  if (codec->getPixels(target, bitmap.getPixels(), bitmap.rowBytes()) !=
      SkCodec::kSuccess) {
    return gfx::ImageSkia();
  }
  // PNG and some other codecs cannot downsample during decoding.
  const int decoded_longest = std::max(bitmap.width(), bitmap.height());
  if (decoded_longest > max_px) {
    bitmap = skia::ImageOperations::Resize(
        bitmap, skia::ImageOperations::RESIZE_BEST,
        std::max(1, static_cast<int>(static_cast<int64_t>(bitmap.width()) *
                                     max_px / decoded_longest)),
        std::max(1, static_cast<int>(static_cast<int64_t>(bitmap.height()) *
                                     max_px / decoded_longest)));
    if (bitmap.drawsNothing()) {
      return gfx::ImageSkia();
    }
  }
  const SkEncodedOrigin origin = codec->getOrigin();
  if (origin != kTopLeft_SkEncodedOrigin) {
    SkBitmap oriented;
    const SkImageInfo oriented_info =
        SkEncodedOriginSwapsWidthHeight(origin)
            ? SkPixmapUtils::SwapWidthHeight(bitmap.info())
            : bitmap.info();
    if (!oriented.tryAllocPixels(oriented_info) ||
        !SkPixmapUtils::Orient(oriented.pixmap(), bitmap.pixmap(), origin)) {
      return gfx::ImageSkia();
    }
    bitmap = std::move(oriented);
  }
  bitmap.setImmutable();
  gfx::ImageSkia image;
  image.AddRepresentation(gfx::ImageSkiaRep(bitmap, 1.0f));
  return image;
}

}  // namespace

base::FilePath GetMacScreenshotsDirectory() {
  base::FilePath pictures;
  if (!base::PathService::Get(chrome::DIR_USER_PICTURES, &pictures)) {
    pictures = base::GetHomeDir().AppendASCII("Pictures");
  }
  return pictures.AppendASCII("Screenshots");
}

void GenerateMediaThumbnailMac(
    const base::FilePath& path,
    int max_px,
    base::OnceCallback<void(gfx::ImageSkia)> callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&DecodeImage, path, max_px), std::move(callback));
}

void DecodeMediaPreviewMac(const base::FilePath& path,
                           bool is_video,
                           int max_px,
                           base::OnceCallback<void(gfx::ImageSkia)> callback) {
  if (is_video) {
    // ponytail: no video poster frame on Linux yet; callers show the empty
    // image. Chromium's ffmpeg could be asked for one frame if this matters.
    std::move(callback).Run(gfx::ImageSkia());
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&DecodeImage, path, max_px), std::move(callback));
}

void OpenMediaInPreviewMac(const base::FilePath& path, bool /*is_video*/) {
  // Linux ignores the Profile argument; no loaded Profile is needed.
  platform_util::OpenItem(/*profile=*/nullptr, path, platform_util::OPEN_FILE,
                          /*callback=*/{});
}

void RevealMediaInFinderMac(const base::FilePath& path) {
  platform_util::ShowItemInFolder(/*profile=*/nullptr, path);
}

void CopyMediaFileMac(const base::FilePath& path, bool is_video) {
  ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
  writer.WriteFilenames(
      ui::FileInfosToURIList({ui::FileInfo(path, base::FilePath())}));
  if (!is_video) {
    // ponytail: decoded on the UI thread, bounded by kMaxMediaPreviewBytes.
    const gfx::ImageSkia image =
        DecodeImage(path, kMediaLightboxMaxPx, /*check_size_limit=*/true);
    if (!image.isNull()) {
      writer.WriteImage(*image.bitmap());
    }
  }
}

}  // namespace myarc
