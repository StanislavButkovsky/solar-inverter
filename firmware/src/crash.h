// Перехват panic/exception ESP32: сохранение crash info в LittleFS и отправка в Telegram.
//
// При краше ESP32 вызывает panic handler. Мы сохраняем стек и регистры в
// LittleFS (/crash.log), а при следующем старте — проверяем файл и отправляем
// в Telegram, если бот подключён.
//
// Формат crash.log:
//   time=<epoch>
//   reason=<0-255>
//   task=<task_name>
//   pc=<hex>
//   excvaddr=<hex>
//   backtrace=<hex hex hex ...>
//
// Для декодирования:
//   xtensa-esp32s3-elf-addr2line -p -f -e firmware.elf <pc>

#pragma once
#include <Arduino.h>

// Инициализация: зарегистрировать panic handler. Вызвать один раз в setup().
void crashInit();

// Проверить и отправить crash log в Telegram. Вызвать после tgStart().
void crashCheckAndSend();

// Прочитать crash log из LittleFS.
String crashReadLog();

// Удалить crash log.
void crashClearLog();
