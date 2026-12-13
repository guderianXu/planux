#include "../greeter-policy.h"
#include <assert.h>

int main(void)
{
    assert(greeter_name_valid("a", 1));
    assert(greeter_name_valid("dev_user-2", 10));
    assert(greeter_name_valid("abcdefghijklmnopqrstuvwxyz123456", 32));
    assert(!greeter_name_valid("abcdefghijklmnopqrstuvwxyz1234567", 33));
    assert(!greeter_name_valid("", 0));
    assert(!greeter_name_valid("0name", 5));
    assert(!greeter_name_valid("-name", 5));
    assert(!greeter_name_valid("Name", 4));
    assert(!greeter_name_valid("a:b", 3));
    assert(!greeter_name_valid("a b", 3));
    assert(!greeter_name_valid("a\0b", 3));
    assert(greeter_mode("*", 0) == GREETER_SETUP);
    assert(greeter_mode("*", 1) == GREETER_DISABLED);
    assert(greeter_mode("!$6$an-existing-hash", 0) == GREETER_DISABLED);
    assert(greeter_mode("!", 0) == GREETER_DISABLED);
    assert(greeter_mode("", 0) == GREETER_DISABLED);
    assert(greeter_mode(NULL, 0) == GREETER_DISABLED);
    assert(greeter_mode("$6$an-existing-hash", 0) == GREETER_LOGIN);
    assert(greeter_mode("$6$an-existing-hash", 1) == GREETER_LOGIN);
    assert(greeter_secret_valid("tres", 4, GREETER_LOGIN));
    assert(!greeter_secret_valid("", 0, GREETER_SETUP));
    assert(greeter_secret_valid("a", 1, GREETER_SETUP));
    assert(greeter_secret_valid("a", 1, GREETER_LOGIN));
    char long_secret[GREETER_SECRET_MAX + 1];
    memset(long_secret, 'a', sizeof(long_secret));
    assert(greeter_secret_valid(long_secret, GREETER_SECRET_MAX, GREETER_SETUP));
    assert(!greeter_secret_valid(long_secret, sizeof(long_secret), GREETER_SETUP));
    assert(greeter_secret_valid("une-phrase", 10, GREETER_SETUP));
    assert(!greeter_secret_valid("word\nother", 10, GREETER_LOGIN));
    assert(!greeter_secret_valid("word\0other", 10, GREETER_LOGIN));
    assert(!greeter_secret_valid("", 0, GREETER_LOGIN));
    return 0;
}
