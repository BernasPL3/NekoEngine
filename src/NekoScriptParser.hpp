#pragma once
#include <cctype>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace neko {
// contexto de execução: ponteiros para pos/rot (xyz) do objeto
struct Ctx { float dt = 0; float* pos = nullptr; float* rot = nullptr; std::function<bool(char)> key; };

// AST: op = n num | s str | v var | c chamada | u neg | + - * /
struct Expr { char op = 0; double num = 0; std::string s; std::vector<std::unique_ptr<Expr>> a; };
using E = std::unique_ptr<Expr>;
struct Stmt { enum K { Always, When, Call } k = Call; E e; std::vector<Stmt> body; };
struct Actor { std::string name; std::vector<Stmt> body; };

inline double eval(const Expr& e, Ctx& c) {
  auto A = [&](size_t i) { return i < e.a.size() ? eval(*e.a[i], c) : 0.; };
  switch (e.op) {
    case 'n': return e.num;
    case 'u': return -A(0);
    case '+': return A(0) + A(1);
    case '-': return A(0) - A(1);
    case '*': return A(0) * A(1);
    case '/': { double d = A(1); return d != 0 ? A(0) / d : 0; }
    case 'v': return e.s == "dt" ? c.dt : e.s == "verdadeiro" ? 1 : 0;
    case 'c':
      if (e.s == "Tecla.Pressionada")
        return !e.a.empty() && e.a[0]->op == 's' && !e.a[0]->s.empty() && c.key &&
               c.key((char)std::toupper((unsigned char)e.a[0]->s[0]));
      if (e.s == "mover" && c.pos) { for (int i = 0; i < 3; ++i) c.pos[i] += (float)A(i); return 0; }
      if (e.s == "girar" && c.rot) { for (int i = 0; i < 3; ++i) c.rot[i] += (float)A(i); return 0; }
      throw std::runtime_error("funcao desconhecida: " + e.s);
  }
  return 0;
}
inline void run(const std::vector<Stmt>& b, Ctx& c) {
  for (auto& s : b) {
    if (s.k == Stmt::Always) run(s.body, c);
    else if (s.k == Stmt::When) { if (eval(*s.e, c) != 0) run(s.body, c); }
    else eval(*s.e, c);
  }
}

struct Script {
  std::vector<Actor> actors;
  void tick(Ctx& c) const { for (auto& a : actors) run(a.body, c); }  // 1x por frame
  static Script load(const std::string& path);
};

// lexer: i=ident n=num s=str p=pontuação e=fim
struct Tok { char t; std::string s; double n = 0; };
inline std::vector<Tok> lex(const std::string& src) {
  std::vector<Tok> r; size_t i = 0, n = src.size();
  auto idc = [](unsigned char c) { return std::isalnum(c) || c == '_' || c >= 128; };
  while (i < n) {
    unsigned char c = src[i];
    if (std::isspace(c)) { ++i; continue; }
    if (c == '/' && i + 1 < n && src[i + 1] == '/') { while (i < n && src[i] != '\n') ++i; continue; }
    if (std::isalpha(c) || c == '_' || c >= 128) {
      size_t j = i; while (j < n && idc(src[j])) ++j;
      r.push_back({'i', src.substr(i, j - i)}); i = j;
    } else if (std::isdigit(c)) {
      size_t j = 0; double v = std::stod(src.substr(i), &j); r.push_back({'n', "", v}); i += j;
    } else if (c == '\'' || c == '"') {
      size_t j = src.find((char)c, i + 1);
      if (j == std::string::npos) throw std::runtime_error("string nao fechada");
      r.push_back({'s', src.substr(i + 1, j - i - 1)}); i = j + 1;
    } else { r.push_back({'p', std::string(1, src[i])}); ++i; }
  }
  r.push_back({'e', ""}); return r;
}

// parser descendente recursivo
struct Parser {
  std::vector<Tok> t; size_t i = 0;
  explicit Parser(std::vector<Tok> v) : t(std::move(v)) {}
  bool eat(const char* s) { if ((t[i].t == 'p' || t[i].t == 'i') && t[i].s == s) { ++i; return true; } return false; }
  void need(const char* s) { if (!eat(s)) throw std::runtime_error(std::string("esperado '") + s + "' perto de '" + t[i].s + "'"); }
  std::string ident() { if (t[i].t != 'i') throw std::runtime_error("identificador esperado perto de '" + t[i].s + "'"); return t[i++].s; }
  static E mk(char op) { auto e = std::make_unique<Expr>(); e->op = op; return e; }
  bool isOp(const char* a, const char* b) const { return t[i].t == 'p' && (t[i].s == a || t[i].s == b); }

  Script prog() {
    Script s;
    while (t[i].t != 'e') { need("ator"); Actor a; a.name = ident(); a.body = block(); s.actors.push_back(std::move(a)); }
    return s;
  }
  std::vector<Stmt> block() {
    need("{"); std::vector<Stmt> b;
    while (!eat("}")) { if (t[i].t == 'e') throw std::runtime_error("'}' ausente"); b.push_back(stmt()); }
    return b;
  }
  Stmt stmt() {
    Stmt s;
    if (eat("sempre")) { s.k = Stmt::Always; s.body = block(); }
    else if (eat("quando")) { s.k = Stmt::When; s.e = expr(); s.body = block(); }
    else { s.e = expr(); eat(";"); }
    return s;
  }
  E expr() {
    E l = term();
    while (isOp("+", "-")) { auto e = mk(t[i++].s[0]); e->a.push_back(std::move(l)); e->a.push_back(term()); l = std::move(e); }
    return l;
  }
  E term() {
    E l = unary();
    while (isOp("*", "/")) { auto e = mk(t[i++].s[0]); e->a.push_back(std::move(l)); e->a.push_back(unary()); l = std::move(e); }
    return l;
  }
  E unary() { if (eat("-")) { auto e = mk('u'); e->a.push_back(unary()); return e; } return atom(); }
  E atom() {
    const Tok& k = t[i];
    if (k.t == 'n') { auto e = mk('n'); e->num = k.n; ++i; return e; }
    if (k.t == 's') { auto e = mk('s'); e->s = k.s; ++i; return e; }
    if (k.t == 'i') {
      std::string n = t[i++].s;
      while (eat(".")) n += "." + ident();  // Tecla.Pressionada
      if (eat("(")) {
        auto e = mk('c'); e->s = n;
        if (!eat(")")) { do e->a.push_back(expr()); while (eat(",")); need(")"); }
        return e;
      }
      auto e = mk('v'); e->s = n; return e;
    }
    if (eat("(")) { auto e = expr(); need(")"); return e; }
    throw std::runtime_error("expressao invalida perto de '" + k.s + "'");
  }
};

inline Script Script::load(const std::string& path) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("arquivo nao encontrado: " + path);
  std::stringstream ss; ss << f.rdbuf();
  return Parser(lex(ss.str())).prog();
}
}  // namespace neko