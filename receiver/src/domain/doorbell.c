#include "doorbell.h"
#include <string.h>

/* SHA-256 on its own (FIPS 180-4): Mbed TLS would bring hundreds of KB into
 * the home screen for this one use. */
typedef struct {
  uint32_t h[8];
  uint8_t block[64];
  uint64_t length;
} Sha256;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static uint32_t rotate(uint32_t x, int n) { return x >> n | x << (32 - n); }

static void sha256_block(Sha256 *s) {
  uint32_t w[64], v[8];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)s->block[i * 4] << 24 | (uint32_t)s->block[i * 4 + 1] << 16 |
           (uint32_t)s->block[i * 4 + 2] << 8 | s->block[i * 4 + 3];
  for (int i = 16; i < 64; i++) {
    uint32_t a = w[i - 15], b = w[i - 2];
    w[i] = w[i - 16] + w[i - 7] + (rotate(a, 7) ^ rotate(a, 18) ^ a >> 3) +
           (rotate(b, 17) ^ rotate(b, 19) ^ b >> 10);
  }
  memcpy(v, s->h, sizeof v);
  for (int i = 0; i < 64; i++) {
    uint32_t a = v[0], e = v[4];
    uint32_t t = v[7] + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) +
                 ((e & v[5]) ^ (~e & v[6])) + K[i] + w[i];
    uint32_t u = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) +
                 ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
    memmove(v + 1, v, 7 * sizeof *v);
    v[4] += t;
    v[0] = t + u;
  }
  for (int i = 0; i < 8; i++)
    s->h[i] += v[i];
}

static void sha256_start(Sha256 *s) {
  static const uint32_t first[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(s->h, first, sizeof first);
  s->length = 0;
}
static void sha256_add(Sha256 *s, const void *data, unsigned n) {
  const uint8_t *p = data;
  while (n--) {
    s->block[s->length++ % 64] = *p++;
    if (s->length % 64 == 0)
      sha256_block(s);
  }
}
static void sha256_end(Sha256 *s, uint8_t out[32]) {
  uint64_t bits = s->length * 8;
  uint8_t tail[8];
  for (int i = 0; i < 8; i++)
    tail[i] = (uint8_t)(bits >> (56 - 8 * i));
  sha256_add(s, "\x80", 1);
  while (s->length % 64 != 56)
    sha256_add(s, "", 1);
  sha256_add(s, tail, 8);
  for (int i = 0; i < 32; i++)
    out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}

/* The key is exactly one SHA-256 block long, so it needs no preparation. */
static void expected_mac(const char *key, const uint8_t nonce[16], uint8_t out[32]) {
  static const char purpose[] = "VitaDrop doorbell";
  uint8_t pad[64];
  Sha256 s;
  for (int i = 0; i < 64; i++)
    pad[i] = (uint8_t)key[i] ^ 0x36;
  sha256_start(&s);
  sha256_add(&s, pad, 64);
  sha256_add(&s, purpose, sizeof purpose - 1);
  sha256_add(&s, nonce, 16);
  sha256_end(&s, out);
  for (int i = 0; i < 64; i++)
    pad[i] = (uint8_t)key[i] ^ 0x5c;
  sha256_start(&s);
  sha256_add(&s, pad, 64);
  sha256_add(&s, out, 32);
  sha256_end(&s, out);
}

bool doorbell_is_ring(const uint8_t *in, int length) {
  return length == 6 + 32 && !memcmp(in, "VDRB1!", 6);
}

bool doorbell_receive(Doorbell *b, const uint8_t *in, int length, uint64_t now,
                      const char *key, const uint8_t random[16],
                      uint8_t out[DOORBELL_PACKET], int *reply) {
  *reply = 0;
  if (length == 6 && !memcmp(in, "VDRB1?", 6)) {
    memcpy(b->nonce, random, 16);
    b->pending = true;
    b->nonce_until = now + 10000;
    memcpy(out, "VDRB1N", 6);
    memcpy(out + 6, b->nonce, 16);
    *reply = 22;
    return false;
  }
  if (!doorbell_is_ring(in, length) || !b->pending || !key)
    return false;
  b->pending = false;
  if (now >= b->nonce_until)
    return false;
  uint8_t mac[32], difference = 0;
  expected_mac(key, b->nonce, mac);
  for (int i = 0; i < 32; i++)
    difference |= mac[i] ^ in[6 + i];
  return !difference;
}

bool doorbell_should_open(Doorbell *b, uint64_t now, bool other_app, char *answer) {
  *answer = other_app ? DOORBELL_BUSY : DOORBELL_OPENING;
  if (other_app || (b->opened && now - b->opened_at < DOORBELL_REST_MS))
    return false;
  b->opened = true;
  b->opened_at = now;
  return true;
}

int doorbell_answer(char answer, uint8_t out[DOORBELL_PACKET]) {
  memcpy(out, "VDRB1=", 6);
  out[6] = (uint8_t)answer;
  return 7;
}
