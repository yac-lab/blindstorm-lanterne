#include "hal/hal_oled.h"

#include <Arduino.h>
#include <Wire.h>
#include <string.h>

#include "config.h"
#include "core/rf_scan_core.h"

#ifdef DISABLED
#undef DISABLED // macro Arduino en conflit avec HalStatus::DISABLED
#endif

namespace bs::hal {

namespace {

constexpr uint8_t kCmd = 0x00U;
constexpr uint8_t kData = 0x40U;
constexpr uint16_t kOledI2cTimeoutMs = 5U;
constexpr size_t kChunk = 16U; // tampon Wire : 1 octet de contrôle + 16 octets
constexpr size_t kWidth = 128U;
constexpr size_t kGlyphW = 5U;
constexpr size_t kCols = kWidth / (kGlyphW + 1U); // 21 caractères par ligne

// Séquence SSD1306 128x64, pompe de charge interne (Heltec), orientation native.
constexpr uint8_t kInit[] = {
    0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x00,
    0xA1, 0xC8, 0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0x2E,
};

// Police 5x7 (colonnes, bit 0 en haut) : espace, % - . / 0-9 : A-Z, point médian.
constexpr char kGlyphChars[] = " %-./0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ";
constexpr size_t kMiddleDot = sizeof(kGlyphChars) - 1U; // index du « · »
constexpr uint8_t kFont[][kGlyphW] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x23, 0x13, 0x08, 0x64, 0x62}, // ' ' '%'
    {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00}, // '-' '.'
    {0x20, 0x10, 0x08, 0x04, 0x02},                                   // '/'
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00}, // 0 1
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31}, // 2 3
    {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, // 4 5
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03}, // 6 7
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, // 8 9
    {0x00, 0x36, 0x36, 0x00, 0x00},                                   // ':'
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, // A B
    {0x3E, 0x41, 0x41, 0x41, 0x22}, {0x7F, 0x41, 0x41, 0x22, 0x1C}, // C D
    {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x01, 0x01}, // E F
    {0x3E, 0x41, 0x41, 0x51, 0x32}, {0x7F, 0x08, 0x08, 0x08, 0x7F}, // G H
    {0x00, 0x41, 0x7F, 0x41, 0x00}, {0x20, 0x40, 0x41, 0x3F, 0x01}, // I J
    {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40}, // K L
    {0x7F, 0x02, 0x04, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, // M N
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, {0x7F, 0x09, 0x09, 0x09, 0x06}, // O P
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46}, // Q R
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7F, 0x01, 0x01}, // S T
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, {0x1F, 0x20, 0x40, 0x20, 0x1F}, // U V
    {0x7F, 0x20, 0x18, 0x20, 0x7F}, {0x63, 0x14, 0x08, 0x14, 0x63}, // W X
    {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}, // Y Z
    {0x00, 0x18, 0x18, 0x00, 0x00},                                   // '·'
};
static_assert(sizeof(kFont) / sizeof(kFont[0]) == kMiddleDot + 1U, "One glyph per character");

uint8_t g_line[kWidth]; // une page (8 lignes de pixels), tampon statique

bool sendCommands(const uint8_t* cmds, size_t n) noexcept {
    for (size_t i = 0U; i < n; i += kChunk) {
        const size_t len = ((n - i) < kChunk) ? (n - i) : kChunk;
        Wire.beginTransmission(bs::hw::kOledI2cAddr);
        Wire.write(kCmd);
        Wire.write(&cmds[i], len);
        if (Wire.endTransmission() != 0U) {
            return false;
        }
    }
    return true;
}

bool writePage(uint8_t page) noexcept {
    const uint8_t window[] = {0x21, 0x00, 0x7F, 0x22, page, page};
    if (!sendCommands(window, sizeof(window))) {
        return false;
    }
    for (size_t i = 0U; i < kWidth; i += kChunk) {
        Wire.beginTransmission(bs::hw::kOledI2cAddr);
        Wire.write(kData);
        Wire.write(&g_line[i], kChunk);
        if (Wire.endTransmission() != 0U) {
            return false;
        }
    }
    return true;
}

int glyphIndex(const char* p, size_t& consumed) noexcept {
    consumed = 1U;
    const uint8_t c = static_cast<uint8_t>(*p);
    if ((c == 0xC2U) && (static_cast<uint8_t>(p[1]) == 0xB7U)) {
        consumed = 2U;
        return static_cast<int>(kMiddleDot);
    }
    const char upper = ((c >= 'a') && (c <= 'z')) ? static_cast<char>(c - 32U) : static_cast<char>(c);
    const char* hit = strchr(kGlyphChars, upper);
    return ((hit == nullptr) || (upper == '\0')) ? 0 : static_cast<int>(hit - kGlyphChars);
}

bool drawText(uint8_t page, const char* text) noexcept {
    memset(g_line, 0, sizeof(g_line));
    size_t col = 0U;
    const char* p = (text == nullptr) ? "" : text;
    while ((*p != '\0') && (col < kCols)) {
        size_t consumed = 1U;
        const int g = glyphIndex(p, consumed);
        memcpy(&g_line[col * (kGlyphW + 1U)], kFont[g], kGlyphW);
        p += consumed;
        ++col;
    }
    return writePage(page);
}

bool drawBar(uint8_t page, uint8_t pct) noexcept {
    const size_t fill = (static_cast<size_t>((pct > 100U) ? 100U : pct) * (kWidth - 2U)) / 100U;
    for (size_t x = 0U; x < kWidth; ++x) {
        const bool edge = (x == 0U) || (x == (kWidth - 1U));
        g_line[x] = edge ? 0x7EU : ((x - 1U) < fill ? 0x7EU : 0x42U);
    }
    return writePage(page);
}

uint32_t contentHash(const char* a, const char* b, const char* c, uint8_t pct) noexcept {
    const char* parts[] = {a, b, c};
    uint32_t h = bs::core::fnv1a32(&pct, 1U);
    for (const char* s : parts) {
        if (s != nullptr) {
            h ^= bs::core::fnv1a32(reinterpret_cast<const uint8_t*>(s), strlen(s));
            h *= 16777619U;
        }
    }
    return h;
}

} // namespace

void ScanOled::open() noexcept {
    if (open_) {
        return;
    }
    Wire.begin(bs::hw::kPinOledSda, bs::hw::kPinOledScl, bs::hw::kI2cFreqHz);
    Wire.setTimeOut(kOledI2cTimeoutMs);
    open_ = true;
    last_hash_ = 0U;
    if (!sendCommands(kInit, sizeof(kInit))) {
        return; // écran muet : les appels suivants échouent sans bloquer
    }
    memset(g_line, 0, sizeof(g_line));
    for (uint8_t page = 0U; page < 8U; ++page) {
        (void)writePage(page);
    }
    const uint8_t on = 0xAFU;
    (void)sendCommands(&on, 1U);
}

void ScanOled::show(const char* title, const char* detail, const char* footer,
                    uint8_t progress_pct) noexcept {
    if (!open_) {
        return;
    }
    const uint32_t hash = contentHash(title, detail, footer, progress_pct);
    if (hash == last_hash_) {
        return; // rien de neuf : aucune écriture I2C
    }
    last_hash_ = hash;
    (void)drawText(1U, title);
    (void)drawText(3U, detail);
    (void)drawBar(5U, progress_pct);
    (void)drawText(7U, footer);
}

void ScanOled::close() noexcept {
    if (!open_) {
        return;
    }
    memset(g_line, 0, sizeof(g_line));
    for (uint8_t page = 0U; page < 8U; ++page) {
        (void)writePage(page);
    }
    const uint8_t off = 0xAEU; // retour à l'état normal : écran éteint, Vext maintenu
    (void)sendCommands(&off, 1U);
    Wire.end();
    open_ = false;
}

} // namespace bs::hal
