#include "ExpressionEvaluator.h"

#include <cctype>
#include <cmath>
#include <locale>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace Common
{
namespace
{
class Parser
{
public:
  Parser(std::string_view text, double x) : m_text(text), m_x(x) {}

  double parse()
  {
    const double value = parseAdditive();
    skipSpaces();
    if (m_pos != m_text.size())
      fail("unexpected '" + std::string(1, m_text[m_pos]) + "'");
    return value;
  }

private:
  [[noreturn]] static void fail(const std::string& message) { throw std::runtime_error(message); }

  void skipSpaces()
  {
    while (m_pos < m_text.size() && std::isspace(static_cast<unsigned char>(m_text[m_pos])))
      ++m_pos;
  }

  bool consume(const char c)
  {
    skipSpaces();
    if (m_pos < m_text.size() && m_text[m_pos] == c)
    {
      ++m_pos;
      return true;
    }
    return false;
  }

  double parseAdditive()
  {
    double value = parseMultiplicative();
    while (true)
    {
      if (consume('+'))
        value += parseMultiplicative();
      else if (consume('-'))
        value -= parseMultiplicative();
      else
        return value;
    }
  }

  double parseMultiplicative()
  {
    double value = parseUnary();
    while (true)
    {
      if (consume('*'))
        value *= parseUnary();
      else if (consume('/'))
        value /= parseUnary();
      else if (consume('%'))
        value = std::fmod(value, parseUnary());
      else
        return value;
    }
  }

  // -x^2 == -(x^2)
  double parseUnary()
  {
    if (consume('-'))
      return -parseUnary();
    if (consume('+'))
      return parseUnary();
    return parsePower();
  }

  double parsePower()
  {
    const double base = parsePrimary();
    if (consume('^'))
      return std::pow(base, parseUnary());
    return base;
  }

  double parsePrimary()
  {
    skipSpaces();
    if (m_pos >= m_text.size())
      fail("unexpected end of expression");

    if (consume('('))
    {
      const double value = parseAdditive();
      if (!consume(')'))
        fail("missing ')'");
      return value;
    }

    const char c = m_text[m_pos];
    if (std::isdigit(static_cast<unsigned char>(c)) || c == '.')
      return parseNumber();
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_')
      return parseIdentifier();

    fail("unexpected '" + std::string(1, c) + "'");
  }

  double parseNumber()
  {
    const auto isDigit = [this](const size_t pos, const bool hex = false) {
      if (pos >= m_text.size())
        return false;
      const auto c = static_cast<unsigned char>(m_text[pos]);
      return hex ? std::isxdigit(c) != 0 : std::isdigit(c) != 0;
    };

    const size_t start = m_pos;
    if (m_text.substr(m_pos, 2) == "0x" || m_text.substr(m_pos, 2) == "0X")
    {
      m_pos += 2;
      while (isDigit(m_pos, true))
        ++m_pos;
      if (m_pos == start + 2)
        fail("invalid hexadecimal number");
      try
      {
        return static_cast<double>(
            std::stoull(std::string(m_text.substr(start + 2, m_pos - start - 2)), nullptr, 16));
      }
      catch (const std::out_of_range&)
      {
        fail("hexadecimal number too large");
      }
    }

    while (isDigit(m_pos))
      ++m_pos;
    if (m_pos < m_text.size() && m_text[m_pos] == '.')
      ++m_pos;
    while (isDigit(m_pos))
      ++m_pos;
    if (m_pos == start + 1 && m_text[start] == '.')
      fail("invalid number");
    if (m_pos < m_text.size() && (m_text[m_pos] == 'e' || m_text[m_pos] == 'E'))
    {
      size_t exponent = m_pos + 1;
      if (exponent < m_text.size() && (m_text[exponent] == '+' || m_text[exponent] == '-'))
        ++exponent;
      if (isDigit(exponent))
      {
        m_pos = exponent;
        while (isDigit(m_pos))
          ++m_pos;
      }
    }

    // strtod would depend on the C locale, which Qt sets from the environment
    std::istringstream stream{std::string(m_text.substr(start, m_pos - start))};
    stream.imbue(std::locale::classic());
    double value = 0.0;
    stream >> value;
    return value;
  }

  double parseIdentifier()
  {
    const size_t start = m_pos;
    while (m_pos < m_text.size() &&
           (std::isalnum(static_cast<unsigned char>(m_text[m_pos])) || m_text[m_pos] == '_'))
      ++m_pos;
    std::string name(m_text.substr(start, m_pos - start));
    for (char& ch : name)
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

    if (name == "x")
      return m_x;
    if (name == "pi")
      return std::numbers::pi;
    if (name == "e")
      return std::numbers::e;

    if (!consume('('))
      fail("unknown variable '" + name + "'");
    std::vector<double> args;
    if (!consume(')'))
    {
      do
        args.push_back(parseAdditive());
      while (consume(','));
      if (!consume(')'))
        fail("missing ')' after arguments of " + name);
    }
    return callFunction(name, args);
  }

  static double callFunction(const std::string& name, const std::vector<double>& args)
  {
    using Unary = double (*)(double);
    using Binary = double (*)(double, double);
    static const std::pair<const char*, Unary> unaryFunctions[] = {
        {"abs", [](double v) { return std::fabs(v); }},
        {"sqrt", [](double v) { return std::sqrt(v); }},
        {"cbrt", [](double v) { return std::cbrt(v); }},
        {"exp", [](double v) { return std::exp(v); }},
        {"log", [](double v) { return std::log(v); }},
        {"ln", [](double v) { return std::log(v); }},
        {"log2", [](double v) { return std::log2(v); }},
        {"log10", [](double v) { return std::log10(v); }},
        {"sin", [](double v) { return std::sin(v); }},
        {"cos", [](double v) { return std::cos(v); }},
        {"tan", [](double v) { return std::tan(v); }},
        {"asin", [](double v) { return std::asin(v); }},
        {"acos", [](double v) { return std::acos(v); }},
        {"atan", [](double v) { return std::atan(v); }},
        {"floor", [](double v) { return std::floor(v); }},
        {"ceil", [](double v) { return std::ceil(v); }},
        {"round", [](double v) { return std::round(v); }},
        {"trunc", [](double v) { return std::trunc(v); }},
    };
    static const std::pair<const char*, Binary> binaryFunctions[] = {
        {"atan2", [](double a, double b) { return std::atan2(a, b); }},
        {"min", [](double a, double b) { return std::fmin(a, b); }},
        {"max", [](double a, double b) { return std::fmax(a, b); }},
        {"pow", [](double a, double b) { return std::pow(a, b); }},
        {"hypot", [](double a, double b) { return std::hypot(a, b); }},
    };

    for (const auto& [fname, function] : unaryFunctions)
    {
      if (name == fname)
      {
        if (args.size() != 1)
          fail(name + " takes 1 argument");
        return function(args[0]);
      }
    }
    for (const auto& [fname, function] : binaryFunctions)
    {
      if (name == fname)
      {
        if (args.size() != 2)
          fail(name + " takes 2 arguments");
        return function(args[0], args[1]);
      }
    }
    fail("unknown function '" + name + "'");
  }

  std::string_view m_text;
  size_t m_pos = 0;
  double m_x;
};
}  // namespace

std::optional<double> evaluateExpression(const std::string_view expression, const double x,
                                         std::string* const error)
{
  try
  {
    return Parser(expression, x).parse();
  }
  catch (const std::runtime_error& e)
  {
    if (error)
      *error = e.what();
    return std::nullopt;
  }
}
}  // namespace Common
