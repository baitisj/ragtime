// ragtime::tr, trn and subst: English with no translator, the translator's
// words with one, and placeholders moved about as a translation may.

#include "Check.h"
#include "ragtime/Translate.h"

#include <cstring>

using namespace ragtime;

namespace
{
std::string toFrench(const char* msgid)
{
    if (std::strcmp(msgid, "Heard {0}'s roll call") == 0) return "Appel de {0} entendu";
    return msgid;
}

std::string toFrenchPlural(const char* singular, const char* plural, unsigned long n)
{
    if (std::strcmp(singular, "{0} burst") == 0) return n <= 1 ? "{0} salve" : "{0} salves";
    return n == 1 ? singular : plural;
}
} // namespace

int main()
{
    // No translator: the English as written.
    CHECK_EQ(tr("Heard {0}'s roll call"), std::string("Heard {0}'s roll call"));
    CHECK_EQ(trn("{0} burst", "{0} bursts", 1), std::string("{0} burst"));
    CHECK_EQ(trn("{0} burst", "{0} bursts", 0), std::string("{0} bursts"));
    CHECK_EQ(trn("{0} burst", "{0} bursts", 2), std::string("{0} bursts"));

    // subst: in order, out of order, repeated, braces of their own, and
    // what doesn't name an argument left as it is.
    CHECK_EQ(subst("{0} heard {1}", {"W1AW", "KC2G"}), std::string("W1AW heard KC2G"));
    CHECK_EQ(subst("{1} entendu par {0}", {"W1AW", "KC2G"}), std::string("KC2G entendu par W1AW"));
    CHECK_EQ(subst("{0}, {0}", {"73"}), std::string("73, 73"));
    CHECK_EQ(subst("{{0}} is {0}", {"x"}), std::string("{0} is x"));
    CHECK_EQ(subst("{2} {x} {", {"a"}), std::string(" {x} {"));
    CHECK_EQ(subst("", {"a"}), std::string());

    // A translator handed in: its words, and plural forms by its rule
    // (French counts 0 as singular).
    setTranslators(toFrench, toFrenchPlural);
    CHECK_EQ(subst(tr("Heard {0}'s roll call"), {"W1AW"}), std::string("Appel de W1AW entendu"));
    CHECK_EQ(tr("Not translated"), std::string("Not translated"));
    CHECK_EQ(subst(trn("{0} burst", "{0} bursts", 0), {"0"}), std::string("0 salve"));
    CHECK_EQ(subst(trn("{0} burst", "{0} bursts", 3), {"3"}), std::string("3 salves"));

    // And back to English.
    setTranslators(nullptr, nullptr);
    CHECK_EQ(tr("Heard {0}'s roll call"), std::string("Heard {0}'s roll call"));
    return ragtime_test::finish();
}
