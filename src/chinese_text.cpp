#include "chinese_text.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H

#include "board_config.h"
#include "display.h"

// Temporary investigation switch, shared with galaxy.cpp. Off by default;
// enable with -DLYREBIRD_GALAXY_DIAG=1.
#ifndef LYREBIRD_GALAXY_DIAG
#define LYREBIRD_GALAXY_DIAG 0
#endif

// Rendered-on-the-fly glyph count (only meaningful when the cache misses): one
// FT_Load_Char call per uncached glyph in renderText(). Diagnostics read and
// reset this every second.
#if LYREBIRD_GALAXY_DIAG
uint32_t g_fontGlyphRenders = 0;
#endif

#if LYREBIRD_HAS_SDMMC
#include <SD_MMC.h>
#else
#include <SdFat.h>
#include <SPI.h>
extern SdFs s_sdfat;
#endif

namespace {
FT_Library s_library = nullptr;
FT_Face s_face = nullptr;
FT_StreamRec s_stream = {};
bool s_ready = false;
bool s_mounted = false;
uint16_t s_pixels[480 * 64];

#if LYREBIRD_HAS_SDMMC
using FontFile = File;
const char* const FONT_PATHS[] = {
    "/sdcard/NotoSansSC.ttf",
    "/sdcard/NotoSansSC[wght].ttf",
    "/sdcard/NotoSansCJKsc-Regular.ttf",
    "/sdcard/font.ttf",
};
#else
using FontFile = FsFile;
const char* const FONT_PATHS[] = {
    "/NotoSansSC.ttf",
    "/NotoSansSC[wght].ttf",
    "/NotoSansCJKsc-Regular.ttf",
    "/font.ttf",
};
#endif

unsigned long fontStreamRead(FT_Stream stream, unsigned long offset,
                             unsigned char* buffer, unsigned long count) {
    FontFile* file = static_cast<FontFile*>(stream->descriptor.pointer);
    if (!file || !file->seek(offset)) return count == 0 ? 1UL : 0UL;
    if (count == 0) return 0;
    return file->read(buffer, count);
}

void fontStreamClose(FT_Stream stream) {
    FontFile* file = static_cast<FontFile*>(stream->descriptor.pointer);
    if (file) {
        file->close();
        delete file;
        stream->descriptor.pointer = nullptr;
    }
}

FT_Error openFont(const char* path) {
#if LYREBIRD_HAS_SDMMC
    FontFile* file = new FontFile(SD_MMC.open(path, FILE_READ));
#else
    FontFile* file = new FontFile(s_sdfat.open(path, O_READ));
#endif
    if (!file || !*file) {
        delete file;
        return FT_Err_Cannot_Open_Resource;
    }
    memset(&s_stream, 0, sizeof(s_stream));
    s_stream.size = file->size();
    s_stream.descriptor.pointer = file;
    s_stream.read = fontStreamRead;
    s_stream.close = fontStreamClose;
    FT_Open_Args args = {};
    args.flags = FT_OPEN_STREAM;
    args.stream = &s_stream;
    FT_Error error = FT_Open_Face(s_library, &args, 0, &s_face);
    if (error == FT_Err_Ok && FT_HAS_MULTIPLE_MASTERS(s_face)) {
        FT_Fixed weight = 400 * 65536;
        error = FT_Set_Var_Design_Coordinates(s_face, 1, &weight);
    }
    return error;
}

uint32_t nextCodepoint(const char*& text) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(text);
    const uint8_t first = *bytes++;
    if (first < 0x80) {
        text = reinterpret_cast<const char*>(bytes);
        return first;
    }
    uint32_t codepoint;
    int continuation;
    if ((first & 0xE0) == 0xC0) {
        codepoint = first & 0x1F;
        continuation = 1;
    } else if ((first & 0xF0) == 0xE0) {
        codepoint = first & 0x0F;
        continuation = 2;
    } else if ((first & 0xF8) == 0xF0) {
        codepoint = first & 0x07;
        continuation = 3;
    } else {
        text = reinterpret_cast<const char*>(bytes);
        return 0xFFFD;
    }
    for (int i = 0; i < continuation; i++) {
        if ((*bytes & 0xC0) != 0x80) {
            text = reinterpret_cast<const char*>(bytes);
            return 0xFFFD;
        }
        codepoint = (codepoint << 6) | (*bytes++ & 0x3F);
    }
    text = reinterpret_cast<const char*>(bytes);
    return codepoint;
}

unsigned int fontPixels(uint8_t size) { return 12U * size; }

uint16_t blendColor(uint16_t fg, uint16_t bg, uint8_t alpha) {
    if (alpha == 0xFF) return fg;
    const uint16_t a = alpha + 1;
    const uint16_t inv = 256 - a;
    const uint8_t r = ((fg >> 11) * a + (bg >> 11) * inv) >> 8;
    const uint8_t g = (((fg >> 5) & 0x3F) * a + ((bg >> 5) & 0x3F) * inv) >> 8;
    const uint8_t b = ((fg & 0x1F) * a + (bg & 0x1F) * inv) >> 8;
    return (r << 11) | (g << 5) | b;
}

struct CachedGlyph {
    uint32_t codepoint = 0;
    int16_t left = 0;
    int16_t top = 0;
    int16_t advance = 0;
    uint16_t width = 0;
    uint16_t rows = 0;
    uint8_t* pixels = nullptr;
};

CachedGlyph s_glyphCache[128];
uint16_t s_glyphCacheCount = 0;
// The size-1 glyph cache (12 px). Separate from the size-2 cache: the shared
// 128 slots are already 103/128 full, and the readout glyphs it needs (digits,
// /, %, 声 and the ASCII alphabet) are a different set rendered at a different
// pixel size. Measured on hardware, rendering these glyphs on the fly (the
// old behaviour for any size != 2) costs ~31 ms per glyph via FT_Load_Char and
// pushed the UI to 2 fps; caching them restores ~24 fps.
CachedGlyph s_glyphCache1[64];
uint16_t s_glyphCache1Count = 0;
int s_cache1Height = 0;
int s_cache1Baseline = 0;
bool s_cache1Built = false;
int s_cacheHeight = 0;
int s_cacheBaseline = 0;
bool s_cacheBuilt = false;

CachedGlyph* findCachedGlyph(uint32_t codepoint) {
    for (uint16_t i = 0; i < s_glyphCacheCount; i++) {
        if (s_glyphCache[i].codepoint == codepoint) return &s_glyphCache[i];
    }
    return nullptr;
}

static CachedGlyph* findCachedGlyph1(uint32_t codepoint) {
    for (uint16_t i = 0; i < s_glyphCache1Count; i++) {
        if (s_glyphCache1[i].codepoint == codepoint) return &s_glyphCache1[i];
    }
    return nullptr;
}

// Fill one cache slot from the CURRENT FT_Set_Pixel_Sizes state. Shared by both
// size caches so the glyph-to-pixels logic exists once.
static bool cacheGlyph(CachedGlyph* cache, uint16_t& count, uint16_t capacity,
                        uint32_t codepoint) {
    if (count >= capacity) return false;
    for (uint16_t i = 0; i < count; i++) {
        if (cache[i].codepoint == codepoint) return true;  // already there
    }
    if (FT_Load_Char(s_face, codepoint, FT_LOAD_RENDER) != FT_Err_Ok) return false;
    const FT_GlyphSlot glyph = s_face->glyph;
    const size_t bytes = (size_t)glyph->bitmap.width * glyph->bitmap.rows;
    uint8_t* pixels = nullptr;
    if (bytes) {
        pixels = (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!pixels) return false;
        for (unsigned int row = 0; row < glyph->bitmap.rows; row++) {
            memcpy(pixels + row * glyph->bitmap.width,
                   glyph->bitmap.buffer + row * glyph->bitmap.pitch,
                   glyph->bitmap.width);
        }
    }
    CachedGlyph& entry = cache[count++];
    entry.codepoint = codepoint;
    entry.left = glyph->bitmap_left;
    entry.top = glyph->bitmap_top;
    entry.advance = glyph->advance.x >> 6;
    entry.width = glyph->bitmap.width;
    entry.rows = glyph->bitmap.rows;
    entry.pixels = pixels;
    return true;
}

CachedGlyph* cachedGlyph(uint32_t codepoint, uint8_t size) {
    if (size == 2 && s_cacheBuilt) return findCachedGlyph(codepoint);
    if (size == 1 && s_cache1Built) return findCachedGlyph1(codepoint);
    return nullptr;
}

void ensureGlyphCache() {
    if (s_cacheBuilt || !s_face) return;
    s_cacheBuilt = true;
    FT_Set_Pixel_Sizes(s_face, 0, fontPixels(2));
    s_cacheHeight = s_face->size->metrics.height >> 6;
    s_cacheBaseline = s_face->size->metrics.ascender >> 6;
    static const char characters[] =
        "群鸟合唱音量声上一只模式下长按减暂停恢复增已正在关机独标题"
        "0123456789/%DSPv .<>-"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
        ".,'()&";
    // nextCodepoint() consumes from its argument, so walk the set with a
    // moving pointer. cacheGlyph() itself skips codepoints already present.
    const char* p = characters;
    while (*p && s_glyphCacheCount < 128) {
        const uint32_t codepoint = nextCodepoint(p);
        cacheGlyph(s_glyphCache, s_glyphCacheCount, 128, codepoint);
    }
    Serial.printf("font: cached %u glyphs\n", (unsigned)s_glyphCacheCount);

    // Size-1 cache: the readout line ("2/8声 DSP12%" and the ASCII fallback)
    // needs digits, /, %, 声, space and the ASCII alphabet at 12 px. Same
    // characters as the size-2 set keep the two caches aligned; anything not
    // here still renders on the fly (correct, just slower).
    s_cache1Built = true;
    FT_Set_Pixel_Sizes(s_face, 0, fontPixels(1));
    s_cache1Height = s_face->size->metrics.height >> 6;
    s_cache1Baseline = s_face->size->metrics.ascender >> 6;
    p = characters;
    while (*p && s_glyphCache1Count < 64) {
        const uint32_t codepoint = nextCodepoint(p);
        cacheGlyph(s_glyphCache1, s_glyphCache1Count, 64, codepoint);
    }
    Serial.printf("font: cached %u small glyphs\n", (unsigned)s_glyphCache1Count);
}
}  // namespace

namespace {
void loadFontsFromFs() {
    if (!s_library) {
        if (FT_Init_FreeType(&s_library) != FT_Err_Ok) {
            Serial.println("font: FreeType init failed");
            return;
        }
    }
#if LYREBIRD_HAS_SDMMC
    const char* bases[] = {"NotoSansSC.ttf", "NotoSansSC[wght].ttf",
                           "NotoSansCJKsc-Regular.ttf", "font.ttf"};
    for (const char* base : bases) {
        char p1[80], p2[80];
        snprintf(p1, sizeof(p1), "/sdcard/%s", base);
        snprintf(p2, sizeof(p2), "/%s", base);
        const bool e1 = SD_MMC.exists(p1);
        const bool e2 = SD_MMC.exists(p2);
        Serial.printf("font: exists %s=%d  %s=%d\n", p1, (int)e1, p2, (int)e2);
        const char* use = e1 ? p1 : (e2 ? p2 : nullptr);
        if (!use) continue;
        const FT_Error error = openFont(use);
        if (error == FT_Err_Ok) {
            s_ready = true;
            Serial.printf("font: loaded %s\n", use);
            return;
        }
        Serial.printf("font: cannot load %s (error %d)\n", use, error);
    }
    static int s_listCount = 0;
    if (s_listCount < 3) {
        s_listCount++;
        File root = SD_MMC.open("/sdcard");
        Serial.printf("font: list /sdcard open=%d\n", (int)(bool)root);
        if (root) {
            File e = root.openNextFile();
            int n = 0;
            while (e && n < 40) {
                Serial.printf("font:   %s%s (%u)\n", e.isDirectory() ? "[D] " : "",
                              e.name(), (unsigned)e.size());
                e = root.openNextFile();
                n++;
            }
        }
    }
#else
    for (const char* path : FONT_PATHS) {
        const bool exists = s_sdfat.exists(path);
        Serial.printf("font: exists %s = %d\n", path, (int)exists);
        if (!exists) continue;
        const FT_Error error = openFont(path);
        if (error == FT_Err_Ok) {
            s_ready = true;
            Serial.printf("font: loaded %s\n", path);
            return;
        }
        Serial.printf("font: cannot load %s (error %d)\n", path, error);
    }
#endif
    Serial.println("font: no usable Chinese font on SD card");
}
}  // namespace

void chineseTextBegin() {
#if LYREBIRD_HAS_SDMMC
    SD_MMC.setPins(board::SD_CLK, board::SD_CMD, board::SD_D0);
    bool mounted = false;
    for (int attempt = 0; attempt < 3 && !mounted; attempt++) {
        mounted = SD_MMC.begin("/sdcard", true);   // 1-bit mode
        if (!mounted) { SD_MMC.end(); delay(150); }
    }
    Serial.printf("font: SD_MMC mount %s\n", mounted ? "OK" : "FAILED (check card/FAT32)");
    if (!mounted) return;
    s_mounted = true;
    delay(50);
#else
    SPI.begin(board::SD_SCK, board::SD_MISO, board::SD_MOSI, board::SD_CS);
    delay(1000);
    if (!s_sdfat.begin(board::SD_CS, SD_SCK_MHZ(20))) {
        Serial.printf("font: SdFat mount failed code=%02X data=%02X\n",
                      s_sdfat.card()->errorCode(), s_sdfat.card()->errorData());
        return;
    }
    s_mounted = true;
#endif
    loadFontsFromFs();
}

// Keep trying to mount the card / load the font every 3 s until it succeeds.
// Makes diagnostics visible even if the very first boot prints are dropped by
// USB-CDC enumeration, and recovers if the card is inserted later.
void chineseTextMaintain() {
#if LYREBIRD_HAS_SDMMC
    if (s_ready) return;
    static uint32_t last = 0;
    if (millis() - last < 3000) return;
    last = millis();
    if (!s_mounted) {
        SD_MMC.setPins(board::SD_CLK, board::SD_CMD, board::SD_D0);
        if (SD_MMC.begin("/sdcard", true)) {
            s_mounted = true;
            Serial.println("font: SD_MMC mount OK (retry)");
            delay(50);
        } else {
            SD_MMC.end();
            Serial.println("font: SD_MMC still not mounted (exFAT? not inserted?)");
            return;
        }
    }
    loadFontsFromFs();
#endif
}

bool chineseTextReady() { return s_ready; }

int chineseTextWidth(const char* text, uint8_t size) {
    if (!s_ready) return 0;
    ensureGlyphCache();
    if (FT_Set_Pixel_Sizes(s_face, 0, fontPixels(size)) != FT_Err_Ok) return 0;
    int width = 0;
    while (*text) {
        const uint32_t codepoint = nextCodepoint(text);
        const CachedGlyph* cached = cachedGlyph(codepoint, size);
        if (cached) {
            width += cached->advance;
            continue;
        }
        if (FT_Load_Char(s_face, codepoint, FT_LOAD_DEFAULT) != FT_Err_Ok) break;
        width += s_face->glyph->advance.x >> 6;
    }
    return width;
}

namespace {
int renderText(uint16_t* pixels, int bufferWidth, int bufferHeight,
               int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
               const char* text, int* outputHeight) {
    if (!s_ready || !pixels) return 0;
    const int width = chineseTextWidth(text, size);
    if (width <= 0 || x < 0 || y < 0 || x + width > bufferWidth) return 0;
    if (FT_Set_Pixel_Sizes(s_face, 0, fontPixels(size)) != FT_Err_Ok) return 0;
    const int height = (size == 2) ? s_cacheHeight
                      : (size == 1) ? s_cache1Height
                                   : (s_face->size->metrics.height >> 6);
    if (height <= 0 || y + height > bufferHeight) return 0;
    for (int row = 0; row < height; row++) {
        for (int col = 0; col < width; col++) {
            pixels[(y + row) * bufferWidth + x + col] = bg;
        }
    }

    const int baseline = (size == 2) ? s_cacheBaseline
                        : (size == 1) ? s_cache1Baseline
                                      : (s_face->size->metrics.ascender >> 6);
    int penX = 0;
    uint16_t written = 0;
    FT_Error error = FT_Err_Ok;
    while (*text) {
        const uint32_t codepoint = nextCodepoint(text);
        const CachedGlyph* cached = cachedGlyph(codepoint, size);
        int bitmapLeft;
        int bitmapTop;
        int advance;
        unsigned int bitmapWidth;
        unsigned int bitmapRows;
        int bitmapPitch;
        const uint8_t* bitmap;
        if (cached) {
            bitmapLeft = cached->left;
            bitmapTop = cached->top;
            advance = cached->advance;
            bitmapWidth = cached->width;
            bitmapRows = cached->rows;
            bitmapPitch = cached->width;
            bitmap = cached->pixels;
        } else {
            error = FT_Load_Char(s_face, codepoint, FT_LOAD_RENDER);
            if (error != FT_Err_Ok) break;
#if LYREBIRD_GALAXY_DIAG
            g_fontGlyphRenders++;
#endif
            const FT_GlyphSlot glyph = s_face->glyph;
            bitmapLeft = glyph->bitmap_left;
            bitmapTop = glyph->bitmap_top;
            advance = glyph->advance.x >> 6;
            bitmapWidth = glyph->bitmap.width;
            bitmapRows = glyph->bitmap.rows;
            bitmapPitch = glyph->bitmap.pitch;
            bitmap = glyph->bitmap.buffer;
        }
        for (unsigned int row = 0; row < bitmapRows; row++) {
            const int py = baseline - bitmapTop + row;
            if (py < 0 || py >= height) continue;
            for (unsigned int col = 0; col < bitmapWidth; col++) {
                const uint8_t alpha = bitmap[row * bitmapPitch + col];
                if (alpha == 0) continue;
                const int px = penX + bitmapLeft + col;
                if (px >= 0 && px < width) {
                    pixels[(y + py) * bufferWidth + x + px] = blendColor(fg, bg, alpha);
                }
            }
        }
        penX += advance;
        written++;
    }
    if (error != FT_Err_Ok) {
        Serial.printf("font: glyph render error %d after %u characters\n",
                      error, (unsigned)written);
    }
    if (outputHeight) *outputHeight = height;
    return width;
}
}  // namespace

void chineseTextDrawBuffer(uint16_t* pixels, int bufferWidth, int bufferHeight,
                           int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                           const char* text) {
    renderText(pixels, bufferWidth, bufferHeight, x, y, size, fg, bg, text, nullptr);
}

void chineseTextDraw(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                     const char* text) {
    // Render with stride == text width and draw with the same stride; otherwise
    // draw16bitRGBBitmap (which uses 'width' as the row stride) garbles the
    // glyphs whenever width != the render buffer stride.
    const int width = chineseTextWidth(text, size);
    if (width <= 0) return;
    int height = 0;
    renderText(s_pixels, width, 64, 0, 0, size, fg, bg, text, &height);
#if LYREBIRD_DEBUG_TOUCH
    if (y >= 384) Serial.printf("font direct: x=%d y=%d w=%d h=%d\n", x, y, width, height);
#endif
    if (height > 0) displayGfx().draw16bitRGBBitmap(x, y, s_pixels, width, height);
}