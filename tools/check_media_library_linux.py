#!/usr/bin/env python3
"""Check Linux media source contracts without building or launching Chromium.

This is a static regression check, not an image-decoding runtime test.
"""

from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = ' '.join((root / 'browser/foundation/media_library_linux.cc').read_text().split())
build = (root / 'browser/foundation/BUILD.gn').read_text()

assert 'base::GetFileSize' not in source
assert 'base::ReadFileToStringWithMaxSize( path, &data, kMaxMediaPreviewBytes)' in source
assert 'if (!read_ok || data.empty())' in source

# Chromium's Skia build starts with no registered decoders outside the ones
# startup adds (PNG), so MakeFromData needs an explicit list or JPEGs (and WebP)
# come back blank. SkJpegDecoder carries EXIF orientation into getOrigin().
assert '#include "third_party/skia/include/codec/SkJpegDecoder.h"' in source
assert '#include "third_party/skia/include/codec/SkPngRustDecoder.h"' in source
assert '#include "third_party/skia/include/codec/SkWebpDecoder.h"' in source
assert 'SkJpegDecoder::Decoder(),' in source
assert 'SkPngRustDecoder::Decoder(),' in source
assert 'SkWebpDecoder::Decoder(),' in source
assert 'SkCodec::MakeFromData( SkData::MakeWithCopy(data.data(), data.size()), kDecoders)' in source
assert source.count('SkCodec::MakeFromData(') == 1
assert 'if (max_px <= 0)' in source
assert 'SkImageInfo::MakeN32Premul(dimensions.width(), dimensions.height())' in source
assert 'source.makeDimensions' not in source
assert source.index('codec->getPixels') < source.index('skia::ImageOperations::Resize')
assert 'if (decoded_longest > max_px)' in source
assert 'if (bitmap.drawsNothing())' in source
assert 'const SkEncodedOrigin origin = codec->getOrigin()' in source
assert 'SkEncodedOriginSwapsWidthHeight(origin)' in source
assert 'SkPixmapUtils::SwapWidthHeight(bitmap.info())' in source
assert 'SkPixmapUtils::Orient(oriented.pixmap(), bitmap.pixmap(), origin)' in source
assert 'base::LaunchProcess' not in source
assert 'platform_util::OpenItem(/*profile=*/nullptr, path, platform_util::OPEN_FILE,' in source
assert 'platform_util::ShowItemInFolder(/*profile=*/nullptr, path)' in source
assert 'base::PathService::Get(chrome::DIR_USER_PICTURES, &pictures)' in source
assert 'pictures = base::GetHomeDir().AppendASCII("Pictures")' in source
assert 'return pictures.AppendASCII("Screenshots")' in source
for dep in ('//chrome/browser:primitives', '//chrome/common:constants', '//skia'):
    assert f'"{dep}"' in build, dep

print('Linux media source contracts passed (runtime decode not tested).')
