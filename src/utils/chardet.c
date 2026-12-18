#include "ssh_chatter/chardet.h"

static bool sshc_chardet_validate_utf8(const unsigned char *data,
                                       size_t length,
                                       size_t *out_multibyte)
{
    if (data == nullptr || length == 0U) {
        if (out_multibyte != nullptr) {
            *out_multibyte = 0U;
        }
        return true;
    }

    size_t idx = 0U;
    size_t multibyte = 0U;
    while (idx < length) {
        unsigned char lead = data[idx];
        if (lead < 0x80U) {
            ++idx;
            continue;
        }

        /* Strict RFC 3629 validation: reject overlongs (0xC0/0xC1, 0xE0 80..9F,
         * 0xF0 80..8F), UTF-16 surrogates (0xED A0..BF), and > U+10FFFF so
         * CP949/EUC-KR syllables (e.g. 0xC0 0xAF '유', 0xC1 0xA4 '정') are not
         * misclassified as UTF-8. */
        size_t need = 0U;
        unsigned char b1_lo = 0x80U;
        unsigned char b1_hi = 0xBFU;
        if (lead >= 0xC2U && lead <= 0xDFU) {
            need = 1U;
        } else if (lead >= 0xE0U && lead <= 0xEFU) {
            need = 2U;
            if (lead == 0xE0U) {
                b1_lo = 0xA0U;
            } else if (lead == 0xEDU) {
                b1_hi = 0x9FU;
            }
        } else if (lead >= 0xF0U && lead <= 0xF4U) {
            need = 3U;
            if (lead == 0xF0U) {
                b1_lo = 0x90U;
            } else if (lead == 0xF4U) {
                b1_hi = 0x8FU;
            }
        } else {
            return false;
        }

        if (idx + need >= length) {
            return false;
        }

        if (data[idx + 1U] < b1_lo || data[idx + 1U] > b1_hi) {
            return false;
        }
        for (size_t j = 2U; j <= need; ++j) {
            if ((data[idx + j] & 0xC0U) != 0x80U) {
                return false;
            }
        }

        multibyte += need + 1U;
        idx += need + 1U;
    }

    if (out_multibyte != nullptr) {
        *out_multibyte = multibyte;
    }
    return true;
}

bool sshc_chardet_prefers_utf8(const char *data, size_t length)
{
    if (data == nullptr || length == 0U) {
        return false;
    }

    const unsigned char *bytes = (const unsigned char *)data;
    size_t multibyte = 0U;
    if (!sshc_chardet_validate_utf8(bytes, length, &multibyte)) {
        return false;
    }

    if (multibyte == 0U) {
        return false;
    }

    size_t high_bytes = 0U;
    for (size_t idx = 0U; idx < length; ++idx) {
        if (bytes[idx] & 0x80U) {
            ++high_bytes;
        }
    }

    return high_bytes >= 2U;
}
