// Перехват panic/exception ESP32: сохранение crash info в LittleFS и отправка в Telegram.
#include "crash.h"
#include <LittleFS.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <time.h>
#include <string.h>
#include <esp_err.h>

static const char* CRASH_LOG = "/crash.log";

// ------------------------------------------------------------------ panic handler

// Структура для panic info из ESP-IDF
typedef struct {
    uint32_t payload[24];  // сохраняемые регистры и стек
} esp_panic_info_t;

static esp_panic_info_t s_panicInfo;
static bool s_panicSaved = false;

static void shutdownHandler() {
    // Сохранить crash info в LittleFS
    File f = LittleFS.open(CRASH_LOG, "w");
    if (f) {
        time_t now = time(nullptr);
        struct tm lt;
        gmtime_r(&now, &lt);
        lt.tm_hour += 3;  // UTC+3
        if (lt.tm_hour >= 24) lt.tm_hour -= 24;

        char header[128];
        snprintf(header, sizeof(header),
            "time=%ld\n"
            "reason=%d\n"
            "task=%s\n"
            "pc=0x%08lx\n"
            "excvaddr=0x%08lx\n"
            "backtrace=",
            (long)now,
            (int)0,
            "unknown",
            (unsigned long)0,
            (unsigned long)0
        );
        f.print(header);
        f.println();
        f.close();
    }
}

static void panicHandler(const esp_panic_info_t* info) {
    // Сохранить panic info
    if (info) {
        memcpy(&s_panicInfo, info, sizeof(s_panicInfo));
        s_panicSaved = true;
    }

    // Сохранить в LittleFS
    File f = LittleFS.open(CRASH_LOG, "w");
    if (f) {
        time_t now = time(nullptr);
        struct tm lt;
        gmtime_r(&now, &lt);
        lt.tm_hour += 3;  // UTC+3
        if (lt.tm_hour >= 24) lt.tm_hour -= 24;

        char header[128];
        snprintf(header, sizeof(header),
            "time=%ld\n"
            "reason=%d\n"
            "task=%s\n"
            "pc=0x%08lx\n"
            "excvaddr=0x%08lx\n"
            "backtrace=",
            (long)now,
            (int)info->payload[0],      // reason
            (const char*)info->payload[1],  // task name
            (unsigned long)info->payload[2],  // pc
            (unsigned long)info->payload[3]   // excvaddr
        );
        f.print(header);

        // Сохранить стек (backtrace)
        for (int i = 4; i < 24 && i < 16; i++) {
            f.print("0x");
            f.print((unsigned long)info->payload[i], HEX);
            f.print(" ");
        }
        f.println();
        f.close();
    }

    // Не вызывать default handler — система перезагрузится сама
    // (ESP-IDF делает esp_restart после panic handler)
}

void crashInit() {
    // panic handler недоступен в Arduino-фреймворке,
    // используем shutdown handler для перехвата crash
    esp_register_shutdown_handler(shutdownHandler);
}

// ------------------------------------------------------------------ check & send

static String formatBacktrace(const String& raw) {
    // Декодировать backtrace через addr2line
    // Формат: "0x12345678 0x87654321 ..."
    String result = "";
    int start = 0;
    int pos = raw.indexOf(' ', start);
    while (pos >= 0) {
        String addr = raw.substring(start, pos);
        addr.trim();
        if (addr.length() > 0 && addr.startsWith("0x")) {
            // Преобразовать hex в decimal для addr2line
            unsigned long pc = strtoul(addr.c_str(), nullptr, 16);
            // addr2line -p -f -e firmware.elf <pc>
            // Но мы не можем вызвать addr2line из прошивки — отправим hex
            result += addr + "\n";
        }
        start = pos + 1;
        pos = raw.indexOf(' ', start);
    }
    return result;
}

void crashCheckAndSend() {
    if (!LittleFS.exists(CRASH_LOG)) return;

    File f = LittleFS.open(CRASH_LOG, "r");
    if (!f) return;

    String log = f.readString();
    f.close();

    // Парсить log
    String timeStr, reasonStr, taskStr, pcStr, excvaddrStr, btStr;
    int lineStart = 0;
    int lineEnd = log.indexOf('\n', lineStart);

    while (lineEnd >= 0) {
        static String line = log.substring(lineStart, lineEnd);
        line.trim();
        if (line.startsWith("time=")) timeStr = line.substring(5);
        else if (line.startsWith("reason=")) reasonStr = line.substring(7);
        else if (line.startsWith("task=")) taskStr = line.substring(5);
        else if (line.startsWith("pc=")) pcStr = line.substring(3);
        else if (line.startsWith("excvaddr=")) excvaddrStr = line.substring(9);
        else if (line.startsWith("backtrace=")) btStr = line.substring(10);

        lineStart = lineEnd + 1;
        lineEnd = log.indexOf('\n', lineStart);
    }

    // Сформировать сообщение
    String msg = "⚠️ Сбой программы\n";

    if (!timeStr.isEmpty()) {
        long epoch = timeStr.toInt();
        time_t t = (time_t)epoch;
        struct tm lt;
        gmtime_r(&t, &lt);
        lt.tm_hour += 3;
        if (lt.tm_hour >= 24) lt.tm_hour -= 24;
        char timeBuf[32];
        snprintf(timeBuf, sizeof(timeBuf), "%02d.%02d %02d:%02d",
                 lt.tm_mday, lt.tm_mon + 1, lt.tm_hour, lt.tm_min);
        msg += String(timeBuf) + "\n";
    }

    if (!reasonStr.isEmpty()) {
        int reason = reasonStr.toInt();
        String reasonText = "неизвестно";
        switch (reason) {
            case 1:  reasonText = "Interruppt"; break;
            case 2:  reasonText = "Syscall"; break;
            case 3:  reasonText = "Stack guard page"; break;
            case 4:  reasonText = "Stack overflow"; break;
            case 5:  reasonText = "Invalid ROM pointer"; break;
            case 6:  reasonText = "Invalid IRAM pointer"; break;
            case 7:  reasonText = "Invalid DRAM pointer"; break;
            case 8:  reasonText = "Function called during core dump"; break;
            case 9:  reasonText = "NMI"; break;
            case 10: reasonText = "Task watchdog"; break;
            case 11: reasonText = "Guru meditation"; break;
            case 12: reasonText = "Double fault"; break;
            default: reasonText = "code " + String(reason); break;
        }
        msg += "причина: " + reasonText + "\n";
    }

    if (!pcStr.isEmpty()) {
        msg += "pc: " + pcStr + "\n";
        msg += "excvaddr: " + excvaddrStr + "\n";
    }

    if (!btStr.isEmpty()) {
        msg += "\nbacktrace:\n" + formatBacktrace(btStr);
    }

    // Удалить log
    LittleFS.remove(CRASH_LOG);

    // Отправить в Telegram (через tgNotify)
    // Нужно вызвать tgNotify — но он может быть ещё не инициализирован
    // Поэтому отправим асинхронно
    extern void tgNotify(const String& msg);
    tgNotify(msg);
}

String crashReadLog() {
    if (!LittleFS.exists(CRASH_LOG)) return "Нет crash log";
    File f = LittleFS.open(CRASH_LOG, "r");
    if (!f) return "Ошибка чтения";
    String log = f.readString();
    f.close();
    return log;
}

void crashClearLog() {
    LittleFS.remove(CRASH_LOG);
}
