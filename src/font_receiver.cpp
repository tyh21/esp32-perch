#include "font_receiver.h"

#include <Arduino.h>

#include "board_config.h"
#include "display.h"

#if LYREBIRD_HAS_SDMMC

// The SDMMC boards (1.85C / 3.5B) have no SPI SD wiring, so the serial font
// receiver is unavailable there: the font is copied to the card directly.
void fontReceiverRun() {
    Serial.println("FONT_ERROR SDMMC board: copy the font to the card instead");
}

#else

#include <SdFat.h>
#include <SPI.h>

SdFs s_sdfat;

namespace {
uint8_t s_chunk[2048];

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t length) {
    crc = ~crc;
    while (length--) {
        crc ^= *data++;
        for (uint8_t bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320 & (-(int32_t)(crc & 1)));
        }
    }
    return ~crc;
}

String readLine() {
    String line = Serial.readStringUntil('\n');
    line.trim();
    return line;
}

void removePartial(const char* name) {
    String path = String("/") + name + ".part";
    if (s_sdfat.exists(path.c_str())) s_sdfat.remove(path.c_str());
}

bool fail(FsFile& file, const char* name, const String& reason) {
    file.close();
    removePartial(name);
    Serial.printf("FONT_ERROR %s\n", reason.c_str());
    return false;
}

bool receiveFile(const char* name, uint32_t expectedSize, uint32_t expectedCrc) {
    if (strcmp(name, "NotoSansSC.ttf") != 0 && strcmp(name, "OFL.txt") != 0) {
        Serial.println("FONT_ERROR unsupported filename");
        return false;
    }
    if (expectedSize == 0 || expectedSize > 64UL * 1024UL * 1024UL) {
        Serial.println("FONT_ERROR invalid size");
        return false;
    }

    if (s_sdfat.exists(name)) {
        Serial.printf("FONT_ERROR %s already exists\n", name);
        return false;
    }

    String partPath = String("/") + name + ".part";
    FsFile file = s_sdfat.open(partPath.c_str(), O_WRITE | O_CREAT | O_TRUNC);
    if (!file) {
        Serial.printf("FONT_ERROR cannot open %s\n", partPath.c_str());
        return false;
    }

    Serial.printf("FONT_READY %s\n", name);
    uint32_t received = 0;
    uint32_t crc = 0;
    while (received < expectedSize) {
        const size_t wanted = expectedSize - received > sizeof(s_chunk)
            ? sizeof(s_chunk) : expectedSize - received;
        const size_t actual = Serial.readBytes(s_chunk, wanted);
        if (actual != wanted) {
            Serial.printf("FONT_DEBUG chunk wanted=%u actual=%u received=%lu\n",
                          (unsigned)wanted, (unsigned)actual, (unsigned long)received);
            return fail(file, name, "chunk timeout");
        }
        const String line = readLine();
        uint32_t expectedChunkCrc = 0;
        if (sscanf(line.c_str(), "%8lx", &expectedChunkCrc) != 1) {
            return fail(file, name, "missing chunk crc");
        }
        const uint32_t chunkCrc = crc32Update(0, s_chunk, actual);
        if (chunkCrc != expectedChunkCrc) {
            Serial.printf("FONT_RETRY %lu\n", (unsigned long)received);
            continue;
        }
        const size_t written = file.write(s_chunk, actual);
        if (written != actual) {
            Serial.printf("FONT_DEBUG write wanted=%u actual=%u position=%llu size=%llu code=%02X data=%02X\n",
                          (unsigned)actual, (unsigned)written,
                          (unsigned long long)file.position(),
                          (unsigned long long)file.fileSize(),
                          s_sdfat.card()->errorCode(), s_sdfat.card()->errorData());
            return fail(file, name, "write failed");
        }
        received += actual;
        crc = crc32Update(crc, s_chunk, actual);
        Serial.printf("FONT_ACK %lu %08lX\n", (unsigned long)received, (unsigned long)crc);
    }

    if (readLine() != "FONT_END") return fail(file, name, "missing end marker");
    if (received != expectedSize || crc != expectedCrc) return fail(file, name, "file crc mismatch");
    file.close();
    if (!s_sdfat.rename(partPath.c_str(), name)) {
        removePartial(name);
        Serial.println("FONT_ERROR rename failed");
        return false;
    }
    Serial.printf("FONT_DONE %s %08lX\n", name, (unsigned long)crc);
    return true;
}
}

void fontReceiverRun() {
    Serial.setRxBufferSize(4096);
    s_sdfat.end();
    if (!s_sdfat.begin(board::SD_CS, SD_SCK_MHZ(1))) {
        Serial.printf("FONT_ERROR SdFat init code=%02X data=%02X\n",
                      s_sdfat.card()->errorCode(), s_sdfat.card()->errorData());
        return;
    }
    displayGfx().fillScreen(RGB565_BLACK);
    displayGfx().setTextSize(2);
    displayGfx().setTextColor(RGB565_WHITE, RGB565_BLACK);
    displayGfx().setCursor(12, 12);
    displayGfx().print("FONT RECEIVER READY");
    Serial.println("FONT_RECEIVER_READY");
    Serial.setTimeout(3000);

    while (true) {
        char name[32] = {0};
        uint32_t size = 0;
        uint32_t crc = 0;
        const String line = readLine();
        if (line.length() == 0) continue;
        if (sscanf(line.c_str(), "FONT_BEGIN %31s %lu %8lx", name, &size, &crc) != 3) {
            Serial.println("FONT_ERROR invalid begin");
            continue;
        }
        if (receiveFile(name, size, crc)) {
            delay(300);
            esp_restart();
        }
    }
}

#endif  // LYREBIRD_HAS_SDMMC
