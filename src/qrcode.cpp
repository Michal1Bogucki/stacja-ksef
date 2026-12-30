#include "qrcode.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDate>
#include <QVector>
#include <algorithm>
#include <array>
#include <cstdint>

namespace {

struct VersionSpec {
    int version;
    int totalCodewords;
    int dataCodewords;
    int ecPerBlock;
    int g1Blocks;
    int g1Data;
    int g2Blocks;
    int g2Data;
};

// ISO/IEC 18004 Table 9 — Error Correction Level M, Versions 1..10.
constexpr VersionSpec kSpecs[10] = {
    {1,   26,  16, 10, 1, 16, 0, 0},
    {2,   44,  28, 16, 1, 28, 0, 0},
    {3,   70,  44, 26, 1, 44, 0, 0},
    {4,  100,  64, 18, 2, 32, 0, 0},
    {5,  134,  86, 24, 2, 43, 0, 0},
    {6,  172, 108, 16, 4, 27, 0, 0},
    {7,  196, 124, 18, 4, 31, 0, 0},
    {8,  242, 154, 22, 2, 38, 2, 39},
    {9,  292, 182, 22, 3, 36, 2, 37},
    {10, 346, 216, 26, 4, 43, 1, 44},
};

QVector<int> alignmentCenters(int version) {
    switch (version) {
    case 2:  return {6, 18};
    case 3:  return {6, 22};
    case 4:  return {6, 26};
    case 5:  return {6, 30};
    case 6:  return {6, 34};
    case 7:  return {6, 22, 38};
    case 8:  return {6, 24, 42};
    case 9:  return {6, 26, 46};
    case 10: return {6, 28, 50};
    default: return {};
    }
}

uint8_t gfMul(uint8_t x, uint8_t y) {
    uint8_t z = 0;
    for (int i = 7; i >= 0; --i) {
        z = static_cast<uint8_t>((z << 1) ^ ((z >> 7) * 0x1D));
        z ^= static_cast<uint8_t>(((y >> i) & 1) * x);
    }
    return z;
}

QVector<uint8_t> rsGenerator(int degree) {
    QVector<uint8_t> poly(degree, 0);
    poly[degree - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            poly[j] = gfMul(poly[j], root);
            if (j + 1 < degree)
                poly[j] ^= poly[j + 1];
        }
        root = gfMul(root, 0x02);
    }
    return poly;
}

QVector<uint8_t> rsRemainder(const QVector<uint8_t> &data, const QVector<uint8_t> &gen) {
    QVector<uint8_t> rem(gen.size(), 0);
    for (uint8_t b : data) {
        const uint8_t factor = static_cast<uint8_t>(b ^ rem[0]);
        rem.removeFirst();
        rem.push_back(0);
        for (int i = 0; i < gen.size(); ++i)
            rem[i] ^= gfMul(gen[i], factor);
    }
    return rem;
}

int bchFormatInfo(int mask) {
    // EC Level M = binary 00, mask = 0..7.
    const int data = (0 << 3) | (mask & 7);
    int rem = data;
    for (int i = 0; i < 10; ++i)
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    return ((data << 10) | rem) ^ 0x5412;
}

int bchVersionInfo(int version) {
    int rem = version;
    for (int i = 0; i < 12; ++i)
        rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    return (version << 12) | rem;
}

class QrMatrix {
public:
    explicit QrMatrix(int version)
        : m_version(version), m_size(version * 4 + 17),
          m_modules(m_size * m_size, false), m_isFunction(m_size * m_size, false) {
        drawFunctionPatterns();
    }

    int size() const { return m_size; }
    bool module(int x, int y) const { return m_modules[y * m_size + x]; }

    void placeCodewords(const QVector<uint8_t> &codewords) {
        int bitIdx = 0;
        const int totalBits = codewords.size() * 8;
        for (int right = m_size - 1; right >= 1; right -= 2) {
            if (right == 6)
                right = 5;
            for (int vert = 0; vert < m_size; ++vert) {
                for (int j = 0; j < 2; ++j) {
                    const int x = right - j;
                    const bool upward = ((right + 1) & 2) == 0;
                    const int y = upward ? (m_size - 1 - vert) : vert;
                    if (!m_isFunction[y * m_size + x] && bitIdx < totalBits) {
                        const bool bit = ((codewords[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1) != 0;
                        m_modules[y * m_size + x] = bit;
                        ++bitIdx;
                    }
                }
            }
        }
    }

    void applyBestMask() {
        int bestMask = 0;
        long long bestPenalty = (1LL << 60);
        for (int mask = 0; mask < 8; ++mask) {
            applyMask(mask);
            drawFormatBits(mask);
            const long long p = penaltyScore();
            if (p < bestPenalty) {
                bestPenalty = p;
                bestMask = mask;
            }
            applyMask(mask); // XOR toggles back cleanly
        }
        applyMask(bestMask);
        drawFormatBits(bestMask);
    }

private:
    void setFunction(int x, int y, bool dark) {
        m_modules[y * m_size + x] = dark;
        m_isFunction[y * m_size + x] = true;
    }

    void drawFinder(int cx, int cy) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                const int x = cx + dx, y = cy + dy;
                if (x < 0 || x >= m_size || y < 0 || y >= m_size)
                    continue;
                const int dist = std::max(std::abs(dx), std::abs(dy));
                setFunction(x, y, dist != 2 && dist != 4);
            }
        }
    }

    void drawAlignment(int cx, int cy) {
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                const int dist = std::max(std::abs(dx), std::abs(dy));
                setFunction(cx + dx, cy + dy, dist != 1);
            }
        }
    }

    void drawFormatBits(int mask) {
        const int bits = bchFormatInfo(mask);
        for (int i = 0; i <= 5; ++i) setFunction(8, i, ((bits >> i) & 1) != 0);
        setFunction(8, 7, ((bits >> 6) & 1) != 0);
        setFunction(8, 8, ((bits >> 7) & 1) != 0);
        setFunction(7, 8, ((bits >> 8) & 1) != 0);
        for (int i = 9; i < 15; ++i) setFunction(14 - i, 8, ((bits >> i) & 1) != 0);

        for (int i = 0; i < 8; ++i) setFunction(m_size - 1 - i, 8, ((bits >> i) & 1) != 0);
        for (int i = 8; i < 15; ++i) setFunction(8, m_size - 15 + i, ((bits >> i) & 1) != 0);
        setFunction(8, m_size - 8, true); // Dark module
    }

    void drawVersionBits() {
        if (m_version < 7)
            return;
        const int bits = bchVersionInfo(m_version);
        for (int i = 0; i < 18; ++i) {
            const bool bit = ((bits >> i) & 1) != 0;
            const int a = m_size - 11 + (i % 3);
            const int b = i / 3;
            setFunction(a, b, bit);
            setFunction(b, a, bit);
        }
    }

    void drawFunctionPatterns() {
        for (int i = 0; i < m_size; ++i) {
            setFunction(6, i, i % 2 == 0);
            setFunction(i, 6, i % 2 == 0);
        }
        drawFinder(3, 3);
        drawFinder(m_size - 4, 3);
        drawFinder(3, m_size - 4);

        const QVector<int> pos = alignmentCenters(m_version);
        for (int i = 0; i < pos.size(); ++i) {
            for (int j = 0; j < pos.size(); ++j) {
                if ((i == 0 && j == 0) || (i == 0 && j == pos.size() - 1) || (i == pos.size() - 1 && j == 0))
                    continue;
                drawAlignment(pos[i], pos[j]);
            }
        }
        drawFormatBits(0); // Reserve format cells before data placement
        drawVersionBits();
    }

    void applyMask(int mask) {
        for (int y = 0; y < m_size; ++y) {
            for (int x = 0; x < m_size; ++x) {
                if (m_isFunction[y * m_size + x])
                    continue;
                bool invert = false;
                switch (mask) {
                case 0: invert = (x + y) % 2 == 0; break;
                case 1: invert = y % 2 == 0; break;
                case 2: invert = x % 3 == 0; break;
                case 3: invert = (x + y) % 3 == 0; break;
                case 4: invert = (x / 3 + y / 2) % 2 == 0; break;
                case 5: invert = (x * y) % 2 + (x * y) % 3 == 0; break;
                case 6: invert = ((x * y) % 2 + (x * y) % 3) % 2 == 0; break;
                case 7: invert = ((x + y) % 2 + (x * y) % 3) % 2 == 0; break;
                }
                if (invert)
                    m_modules[y * m_size + x] = !m_modules[y * m_size + x];
            }
        }
    }

    long long penaltyScore() const {
        long long score = 0;
        // N1: adjacent same-color runs >= 5 in rows and columns.
        for (int y = 0; y < m_size; ++y) {
            int run = 1;
            for (int x = 1; x < m_size; ++x) {
                if (module(x, y) == module(x - 1, y)) {
                    ++run;
                    if (run == 5) score += 3;
                    else if (run > 5) score += 1;
                } else {
                    run = 1;
                }
            }
        }
        for (int x = 0; x < m_size; ++x) {
            int run = 1;
            for (int y = 1; y < m_size; ++y) {
                if (module(x, y) == module(x, y - 1)) {
                    ++run;
                    if (run == 5) score += 3;
                    else if (run > 5) score += 1;
                } else {
                    run = 1;
                }
            }
        }
        // N2: 2x2 uniform blocks.
        for (int y = 0; y < m_size - 1; ++y) {
            for (int x = 0; x < m_size - 1; ++x) {
                const bool c = module(x, y);
                if (c == module(x + 1, y) && c == module(x, y + 1) && c == module(x + 1, y + 1))
                    score += 3;
            }
        }
        // N4: dark/light balance.
        int dark = 0;
        for (bool m : m_modules)
            if (m) ++dark;
        const int total = m_size * m_size;
        const int k = std::abs(dark * 20 - total * 10) / total;
        score += k * 10;
        return score;
    }

    int m_version;
    int m_size;
    QVector<bool> m_modules;
    QVector<bool> m_isFunction;
};

QString toBase64UrlSha256(const KsefInvoice &invoice) {
    // 1. Prefer KSeF's exact invoiceHash (Base64 or 64-char hex) from metadata/UPO.
    const QString h = invoice.upoHash.trimmed();
    if (!h.isEmpty()) {
        QByteArray raw;
        if (h.size() == 64 && QByteArray::fromHex(h.toLatin1()).size() == 32) {
            raw = QByteArray::fromHex(h.toLatin1());
        } else {
            raw = QByteArray::fromBase64(h.toLatin1());
        }
        if (raw.size() == 32)
            return QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }
    // 2. Fallback: hash the invoice XML (or KSeF number if XML is unavailable).
    const QByteArray source = !invoice.rawXml.isEmpty() ? invoice.rawXml.toUtf8() : invoice.ksefNumber.toUtf8();
    const QByteArray digest = QCryptographicHash::hash(source, QCryptographicHash::Sha256);
    return QString::fromLatin1(digest.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

} // namespace

QString QrCode::buildKsefVerificationUrl(const KsefInvoice &invoice, const QString &environment) {
    const QString sellerNip = Vault::normalizeNip(invoice.sellerNip);
    QDate issue = QDate::fromString(invoice.issueDate.left(10), Qt::ISODate);
    if (!issue.isValid())
        issue = QDate::fromString(invoice.issueDate.left(10), QStringLiteral("dd-MM-yyyy"));
    const QString dateStr = issue.isValid() ? issue.toString(QStringLiteral("dd-MM-yyyy"))
                                            : QDate::currentDate().toString(QStringLiteral("dd-MM-yyyy"));
    const QString hashB64Url = toBase64UrlSha256(invoice);

    QString host = QStringLiteral("https://qr.ksef.mf.gov.pl");
    if (environment == QStringLiteral("test"))
        host = QStringLiteral("https://qr-test.ksef.mf.gov.pl");
    else if (environment == QStringLiteral("demo"))
        host = QStringLiteral("https://qr-demo.ksef.mf.gov.pl");

    return QStringLiteral("%1/invoice/%2/%3/%4").arg(host, sellerNip, dateStr, hashB64Url);
}

QImage QrCode::renderImage(const QString &text, int scale) {
    const QByteArray bytes = text.toUtf8();
    if (bytes.isEmpty() || scale < 1)
        return {};

    // Pick smallest version 1..10 (EC level M) that fits Byte mode payload.
    const VersionSpec *spec = nullptr;
    for (const VersionSpec &s : kSpecs) {
        const int ccBits = (s.version <= 9) ? 8 : 16;
        const int neededBits = 4 + ccBits + bytes.size() * 8;
        if (neededBits <= s.dataCodewords * 8) {
            spec = &s;
            break;
        }
    }
    if (!spec)
        return {};

    // Build bit stream: Mode 0100 (Byte), length, payload bytes, terminator, pad.
    QVector<bool> bits;
    auto pushBits = [&](int value, int count) {
        for (int i = count - 1; i >= 0; --i)
            bits.push_back(((value >> i) & 1) != 0);
    };
    pushBits(0b0100, 4);
    pushBits(bytes.size(), spec->version <= 9 ? 8 : 16);
    for (unsigned char b : bytes)
        pushBits(b, 8);

    const int capacityBits = spec->dataCodewords * 8;
    const int termBits = std::min(4, capacityBits - static_cast<int>(bits.size()));
    pushBits(0, termBits);
    while (bits.size() % 8 != 0)
        bits.push_back(false);

    QVector<uint8_t> data;
    data.reserve(spec->dataCodewords);
    for (int i = 0; i < bits.size(); i += 8) {
        uint8_t byte = 0;
        for (int j = 0; j < 8; ++j)
            byte = static_cast<uint8_t>((byte << 1) | (bits[i + j] ? 1 : 0));
        data.push_back(byte);
    }
    constexpr uint8_t padBytes[2] = {0xEC, 0x11};
    for (int padIdx = 0; data.size() < spec->dataCodewords; ++padIdx)
        data.push_back(padBytes[padIdx & 1]);

    // Split into Reed-Solomon blocks and interleave data + EC codewords.
    const QVector<uint8_t> gen = rsGenerator(spec->ecPerBlock);
    QVector<QVector<uint8_t>> dataBlocks;
    QVector<QVector<uint8_t>> ecBlocks;
    int offset = 0;
    const int totalBlocks = spec->g1Blocks + spec->g2Blocks;
    for (int b = 0; b < totalBlocks; ++b) {
        const int len = (b < spec->g1Blocks) ? spec->g1Data : spec->g2Data;
        QVector<uint8_t> blk = data.mid(offset, len);
        offset += len;
        ecBlocks.push_back(rsRemainder(blk, gen));
        dataBlocks.push_back(blk);
    }

    QVector<uint8_t> finalCodewords;
    finalCodewords.reserve(spec->totalCodewords);
    const int maxDataLen = std::max(spec->g1Data, spec->g2Data);
    for (int i = 0; i < maxDataLen; ++i) {
        for (const auto &blk : dataBlocks)
            if (i < blk.size())
                finalCodewords.push_back(blk[i]);
    }
    for (int i = 0; i < spec->ecPerBlock; ++i) {
        for (const auto &ec : ecBlocks)
            finalCodewords.push_back(ec[i]);
    }

    QrMatrix matrix(spec->version);
    matrix.placeCodewords(finalCodewords);
    matrix.applyBestMask();

    constexpr int quiet = 4;
    const int imgSize = (matrix.size() + quiet * 2) * scale;
    QImage img(imgSize, imgSize, QImage::Format_Mono);
    img.setColor(0, qRgb(255, 255, 255));
    img.setColor(1, qRgb(0, 0, 0));
    img.fill(0);

    for (int y = 0; y < matrix.size(); ++y) {
        for (int x = 0; x < matrix.size(); ++x) {
            if (!matrix.module(x, y))
                continue;
            const int px = (x + quiet) * scale;
            const int py = (y + quiet) * scale;
            for (int dy = 0; dy < scale; ++dy)
                for (int dx = 0; dx < scale; ++dx)
                    img.setPixel(px + dx, py + dy, 1);
        }
    }
    return img;
}

QString QrCode::renderPngDataUri(const QString &text, int scale) {
    const QImage img = renderImage(text, scale);
    if (img.isNull())
        return {};
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    if (!img.save(&buf, "PNG"))
        return {};
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}
