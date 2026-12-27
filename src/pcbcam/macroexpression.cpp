/*
 * MIT License
 *
 * Copyright (c) 2026 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and
 * to permit persons to whom the Software is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies
 * or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 * FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#include "macroexpression.h"

#include <cmath>

namespace {

class Parser
{
public:
    Parser(QByteArrayView text, const QHash<int, double> &variables)
        : text(text), variables(variables)
    {
    }

    std::optional<double> parse()
    {
        double value = sum();
        skipSpaces();
        if (!ok || at != text.size() || !std::isfinite(value))
            return std::nullopt;
        return value;
    }

private:
    void skipSpaces()
    {
        while (at < text.size() && text[at] == ' ')
            ++at;
    }

    bool enter()
    {
        if (depth >= 100) {
            ok = false;
            return false;
        }
        ++depth;
        return true;
    }

    void leave() { --depth; }

    double sum()
    {
        double value = product();
        while (ok) {
            skipSpaces();
            if (at >= text.size() || (text[at] != '+' && text[at] != '-'))
                break;
            char op = text[at++];
            double rhs = product();
            if (!ok)
                break;
            value = op == '+' ? value + rhs : value - rhs;
        }
        return value;
    }

    double product()
    {
        double value = unary();
        while (ok) {
            skipSpaces();
            if (at >= text.size())
                break;
            char op = text[at];
            if (op != 'x' && op != 'X' && op != '/')
                break;
            ++at;
            double rhs = unary();
            if (!ok)
                break;
            if (op == '/') {
                if (rhs == 0) {
                    ok = false;
                    break;
                }
                value /= rhs;
            } else {
                value *= rhs;
            }
        }
        return value;
    }

    double unary()
    {
        skipSpaces();
        bool negative = false;
        while (at < text.size() && (text[at] == '+' || text[at] == '-')) {
            negative = negative != (text[at] == '-');
            ++at;
        }
        double value = primary();
        return negative ? -value : value;
    }

    double primary()
    {
        skipSpaces();
        if (at >= text.size()) {
            ok = false;
            return 0;
        }
        if (text[at] == '(') {
            if (!enter())
                return 0;
            ++at;
            double value = sum();
            skipSpaces();
            if (at >= text.size() || text[at] != ')') {
                ok = false;
                return 0;
            }
            ++at;
            leave();
            return value;
        }
        if (text[at] == '$') {
            ++at;
            int n = 0;
            int digits = 0;
            while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
                if (digits == 9) {
                    ok = false;
                    return 0;
                }
                n = n * 10 + (text[at] - '0');
                ++at;
                ++digits;
            }
            if (digits == 0) {
                ok = false;
                return 0;
            }
            return variables.value(n, 0);
        }
        return number();
    }

    double number()
    {
        qsizetype start = at;
        int dots = 0;
        int digits = 0;
        while (at < text.size()) {
            char c = text[at];
            if (c >= '0' && c <= '9') {
                ++digits;
                ++at;
            } else if (c == '.') {
                ++dots;
                if (dots > 1)
                    break;
                ++at;
            } else {
                break;
            }
        }
        if (digits == 0 || dots > 1) {
            ok = false;
            return 0;
        }
        bool converted = false;
        double value = text.mid(start, at - start).toByteArray().toDouble(&converted);
        if (!converted)
            ok = false;
        return value;
    }

    QByteArrayView text;
    qsizetype at = 0;
    const QHash<int, double> &variables;
    int depth = 0;
    bool ok = true;
};

} // namespace

namespace PcbCam {

std::optional<double> evaluate(QByteArrayView expression, const QHash<int, double> &variables)
{
    Parser parser(expression, variables);
    return parser.parse();
}

} // namespace PcbCam
