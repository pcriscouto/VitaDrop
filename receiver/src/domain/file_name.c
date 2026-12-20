#include "file_name.h"
#include <stdint.h>
#include <string.h>

bool valid_name(const char *s) {
  size_t n = strlen(s);
  if (!n || n > VD_FILE_NAME_MAX || !strcmp(s, ".") || !strcmp(s, "..") ||
      s[n - 1] == ' ' || s[n - 1] == '.')
    return false;
  for (size_t i = 0; i < n;) {
    unsigned char c = (unsigned char)s[i++];
    if (c < 0x80) {
      if (c < 32 || c == 127 || strchr("/\\:*?\"<>|", c))
        return false;
      continue;
    }
    unsigned count;
    uint32_t scalar;
    if (c >= 0xc2 && c <= 0xdf) {
      count = 1;
      scalar = c & 31;
    } else if (c >= 0xe0 && c <= 0xef) {
      count = 2;
      scalar = c & 15;
    } else if (c >= 0xf0 && c <= 0xf4) {
      count = 3;
      scalar = c & 7;
    } else
      return false;
    if (n - i < count)
      return false;
    for (unsigned j = 0; j < count; j++) {
      unsigned char tail = (unsigned char)s[i++];
      if ((tail & 0xc0) != 0x80)
        return false;
      scalar = (scalar << 6) | (tail & 63);
    }
    if ((count == 2 && scalar < 0x800) || (count == 3 && scalar < 0x10000) ||
        (scalar >= 0xd800 && scalar <= 0xdfff) || scalar > 0x10ffff ||
        (scalar >= 0x80 && scalar <= 0x9f))
      return false;
  }
  return true;
}
