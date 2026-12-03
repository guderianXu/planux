#include "../greeter-policy.h"
#include <assert.h>

int main(void)
{
    assert(greeter_mode("*", 0) == GREETER_SETUP);
    assert(greeter_mode("*", 1) == GREETER_DISABLED);
    assert(greeter_mode("!$6$an-existing-hash", 0) == GREETER_DISABLED);
    assert(greeter_mode("!", 0) == GREETER_DISABLED);
    assert(greeter_mode("", 0) == GREETER_DISABLED);
    assert(greeter_mode(NULL, 0) == GREETER_DISABLED);
    assert(greeter_mode("$6$an-existing-hash", 0) == GREETER_LOGIN);
    assert(greeter_mode("$6$an-existing-hash", 1) == GREETER_LOGIN);
    assert(greeter_secret_valid("tres", 4, GREETER_LOGIN));
    assert(!greeter_secret_valid("short", 5, GREETER_SETUP));
    assert(greeter_secret_valid("une-phrase", 10, GREETER_SETUP));
    assert(!greeter_secret_valid("word\nother", 10, GREETER_LOGIN));
    assert(!greeter_secret_valid("word\0other", 10, GREETER_LOGIN));
    assert(!greeter_secret_valid("", 0, GREETER_LOGIN));
    return 0;
}
