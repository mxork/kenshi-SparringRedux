// The odd line from a sparrer.
#pragma once

class Character;

enum Occasion { SAY_START, SAY_YIELD, SAY_WIN };

// 0..n - 1
int sparRandom(int n);
// `c` may say something suited to the occasion; main thread
void speak(Character* c, int session, int id, Occasion occasion);
