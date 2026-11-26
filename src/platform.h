#ifndef PLATFORM_H
#define PLATFORM_H

#include <cstdint>
#include <string>

// Монотонные часы в миллисекундах (для таймера).
int64_t mono_ms();

// Пауза на ms миллисекунд.
void sleep_ms(int ms);

// Свой PID.
int64_t my_pid();

// Путь к своему исполняемому файлу.
std::string self_path();

// Строка времени с миллисекундами: "YYYY-MM-DD HH:MM:SS.mmm".
std::string now_string();

#endif