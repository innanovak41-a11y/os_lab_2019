#ifndef COMMON_H
#define COMMON_H

#include <stdint.h>

// Объявляем функцию, которая теперь будет жить в common.c
uint64_t MultModulo(uint64_t a, uint64_t b, uint64_t mod);

#endif