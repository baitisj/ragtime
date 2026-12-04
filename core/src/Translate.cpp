#include "ragtime/Translate.h"

#include <atomic>
#include <vector>

namespace ragtime
{

namespace
{
std::atomic<Translator> oneFn{nullptr};
std::atomic<PluralTranslator> pluralFn{nullptr};
}

void setTranslators(Translator one, PluralTranslator plural)
{
    oneFn = one;
    pluralFn = plural;
}

std::string tr(const char* msgid)
{
    if (Translator f = oneFn.load()) return f(msgid);
    return msgid;
}

std::string trn(const char* singular, const char* plural, unsigned long n)
{
    if (PluralTranslator f = pluralFn.load()) return f(singular, plural, n);
    return n == 1 ? singular : plural;
}

std::string subst(const std::string& pattern, std::initializer_list<std::string> args)
{
    const std::vector<std::string> list(args);
    std::string out;
    out.reserve(pattern.size() + 32);
    for (size_t i = 0; i < pattern.size(); ++i)
    {
        char c = pattern[i];
        if (c == '{' && i + 1 < pattern.size() && pattern[i + 1] == '{')
        {
            out += '{';
            ++i;
            continue;
        }
        if (c == '}' && i + 1 < pattern.size() && pattern[i + 1] == '}')
        {
            out += '}';
            ++i;
            continue;
        }
        if (c == '{')
        {
            size_t j = i + 1;
            size_t index = 0;
            bool digits = false;
            while (j < pattern.size() && pattern[j] >= '0' && pattern[j] <= '9')
            {
                index = index * 10 + (size_t)(pattern[j] - '0');
                digits = true;
                ++j;
            }
            if (digits && j < pattern.size() && pattern[j] == '}')
            {
                if (index < list.size()) out += list[index];
                i = j;
                continue;
            }
        }
        out += c;
    }
    return out;
}

} // namespace ragtime
