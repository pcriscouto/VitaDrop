#ifndef VITADROP_DOORBELL_H
#define VITADROP_DOORBELL_H
#include <stdbool.h>
#include <stdint.h>

/* The doorbell: with the app closed, a tiny plugin in the console's home
 * screen listens on this UDP port, and the trusted iPhone asks it to open the
 * app. No file and no secret crosses here; the app does all the receiving.
 *
 *   iPhone  VDRB1?                   anyone may ask for a challenge
 *   Vita    VDRB1N + 16 random bytes
 *   iPhone  VDRB1! + HMAC-SHA256(key, "VitaDrop doorbell" + those bytes)
 *   Vita    VDRB1= + one letter      see the answers below
 *
 * The key is the content of trust.state, the digest of the paired token, so a
 * revoked iPhone cannot ring. A challenge works once, for ten seconds.
 * No C library state, no allocation: it runs inside SceShell. */
#define DOORBELL_PORT 8089
#define DOORBELL_KEY 64
#define DOORBELL_PACKET 64
#define DOORBELL_OPENING 'A'
#define DOORBELL_BUSY 'B'   /* a game or another app is open: leave it alone */
#define DOORBELL_FAILED 'E'
/* A second launch request while the first is in progress fails it, and can
 * take the system down with it. */
#define DOORBELL_REST_MS 30000

typedef struct {
  uint8_t nonce[16];
  uint64_t nonce_until, opened_at;
  bool pending, opened;
} Doorbell;

/* Handles one packet. Returns true for a valid ring; otherwise *reply is the
 * length of the answer to send from out, or 0 for silence. */
bool doorbell_receive(Doorbell *bell, const uint8_t *in, int length, uint64_t now_ms,
                      const char *key, const uint8_t random[16],
                      uint8_t out[DOORBELL_PACKET], int *reply);
/* What to do about a valid ring: true when the app must be opened now. */
bool doorbell_should_open(Doorbell *bell, uint64_t now_ms, bool other_app, char *answer);
int doorbell_answer(char answer, uint8_t out[DOORBELL_PACKET]);
/* True when the packet needs the key: spares the card on every other one. */
bool doorbell_is_ring(const uint8_t *in, int length);
#endif
