#ifndef BLINDSTORM_TEST_JSON_READER_H
#define BLINDSTORM_TEST_JSON_READER_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace bs::test {

/// Valeur d'un JSON bien formé, lue sur place sans copie ni allocation : un pointeur dans
/// le texte. Une clé absente donne une valeur manquante, jamais égale à une valeur attendue.
class Json {
public:
    Json() noexcept = default;
    explicit Json(const char* text) noexcept : at_(skipSpace(text)) {}

    bool missing() const noexcept { return at_ == nullptr; }
    bool isNull() const noexcept { return !missing() && *at_ == 'n'; }
    bool isTrue() const noexcept { return !missing() && *at_ == 't'; }

    /// INT64_MIN si la valeur n'est pas un nombre.
    int64_t integer() const noexcept { return isNumber() ? strtoll(at_, nullptr, 10) : INT64_MIN; }
    /// 0 si la valeur n'est pas un nombre.
    double number() const noexcept { return isNumber() ? strtod(at_, nullptr) : 0.0; }

    /// Vrai si la valeur est exactement la chaîne `text` (sans échappement).
    bool is(const char* text) const noexcept { return !missing() && sameString(at_, text); }
    /// Copie la chaîne, échappements `\n`, `\"` et `\\` compris, et rend sa taille : 0 si
    /// ce n'en est pas une ou si elle ne tient pas.
    size_t copyText(char* out, size_t capacity) const noexcept { return copyString(at_, out, capacity); }

    /// Membre d'un objet.
    Json operator[](const char* key) const noexcept {
        for (const char* item = firstItem(); item != nullptr; item = nextItem(item)) {
            if (*at_ == '{' && sameString(item, key)) {
                return Json(valueOf(item));
            }
        }
        return Json();
    }

    /// Nombre de membres d'un objet ou d'éléments d'un tableau.
    size_t size() const noexcept {
        size_t count = 0U;
        for (const char* item = firstItem(); item != nullptr; item = nextItem(item)) {
            ++count;
        }
        return count;
    }
    Json at(size_t index) const noexcept { return Json(valueOf(itemAt(index))); }
    size_t copyKey(size_t index, char* out, size_t capacity) const noexcept {
        return copyString(itemAt(index), out, capacity);
    }

private:
    bool isNumber() const noexcept {
        return !missing() && (*at_ == '-' || (*at_ >= '0' && *at_ <= '9'));
    }

    static const char* skipSpace(const char* p) noexcept {
        while (p != nullptr && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) {
            ++p;
        }
        return p;
    }

    static const char* skipString(const char* p) noexcept {
        for (++p; *p != '\0' && *p != '"'; ++p) {
            if (*p == '\\' && p[1] != '\0') {
                ++p;
            }
        }
        return (*p == '"') ? p + 1 : p;
    }

    static const char* skipValue(const char* p) noexcept {
        if (*p != '{' && *p != '[' && *p != '"') { // nombre, true, false ou null
            return p + strcspn(p, ",]} \t\r\n");
        }
        int depth = 0;
        do {
            if (*p == '"') {
                p = skipString(p);
                continue;
            }
            depth += (*p == '{' || *p == '[') ? 1 : 0;
            depth -= (*p == '}' || *p == ']') ? 1 : 0;
            ++p;
        } while (depth > 0 && *p != '\0');
        return p;
    }

    static bool sameString(const char* p, const char* text) noexcept {
        const size_t len = strlen(text);
        return *p == '"' && strncmp(p + 1, text, len) == 0 && p[1U + len] == '"';
    }

    static size_t copyString(const char* p, char* out, size_t capacity) noexcept {
        size_t len = 0U;
        if (p == nullptr || *p != '"') {
            return 0U;
        }
        for (++p; *p != '\0' && *p != '"'; ++p) {
            char c = *p;
            if (c == '\\') {
                ++p;
                if (*p != 'n' && *p != '"' && *p != '\\') {
                    return 0U; // échappement inutile au contrat
                }
                c = (*p == 'n') ? '\n' : *p;
            }
            if (len + 1U >= capacity) {
                return 0U;
            }
            out[len++] = c;
        }
        out[len] = '\0';
        return len;
    }

    // Un « item » est l'élément d'un tableau, ou la clé d'un membre d'objet.
    const char* firstItem() const noexcept {
        if (missing() || (*at_ != '{' && *at_ != '[')) {
            return nullptr;
        }
        const char* p = skipSpace(at_ + 1);
        return (*p == '\0' || *p == '}' || *p == ']') ? nullptr : p;
    }
    const char* valueOf(const char* item) const noexcept {
        if (item == nullptr || *at_ == '[') {
            return item;
        }
        const char* p = skipSpace(skipString(item));
        return (*p == ':') ? skipSpace(p + 1) : nullptr;
    }
    const char* nextItem(const char* item) const noexcept {
        const char* value = valueOf(item);
        if (value == nullptr) {
            return nullptr;
        }
        const char* p = skipSpace(skipValue(value));
        return (*p == ',') ? skipSpace(p + 1) : nullptr;
    }
    const char* itemAt(size_t index) const noexcept {
        const char* item = firstItem();
        while (item != nullptr && index > 0U) {
            item = nextItem(item);
            --index;
        }
        return item;
    }

    const char* at_ = nullptr;
};

} // namespace bs::test

#endif // BLINDSTORM_TEST_JSON_READER_H
