/* USB HID product text, never an alternative to the SDK's status handshake. */
#include <stdbool.h>
#include <ctype.h>

static bool macdisplay_autoflash_name(const char *name)
{
    if (!name) return false;
    for (; *name; ++name) {
        const char *p = name, *word = "autoflash";
        while (*word) {
            if (word[0] == 'f')
                while (isspace((unsigned char)*p) || *p == '-' || *p == '_') ++p;
            if (tolower((unsigned char)*p) != *word) break;
            ++word;
            ++p;
        }
        if (!*word) return true;
    }
    return false;
}
