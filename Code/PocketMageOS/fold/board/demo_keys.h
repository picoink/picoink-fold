#pragma once

#include <stdbool.h>

typedef enum {
  KD1_KEY_LEFT,
  KD1_KEY_CENTER,
  KD1_KEY_RIGHT,
} Kd1Key;

typedef struct {
  Kd1Key key;
  int raw;
} Kd1KeyPress;

void kd1_keys_init(void);
bool kd1_take_key(Kd1KeyPress* press);
