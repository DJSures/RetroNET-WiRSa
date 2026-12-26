#pragma once
#include "caller.h"
#include "disk.h"

/* The text of a page. A long one goes to the card, because there may be little memory while a list arrives. */
class PageText : public Spool {
public:
  PageText(const String &start = String()) { print(start); }
  PageText &operator+=(const String &text) {

    print(text);

    return *this;
  }
};

/* A request of a browser, and what is sent back. The page for the setup uses it too. */
struct WebRequest {

  Caller &caller;
  String  method, path, query, cookie, host, form;

  bool   read();
  String value(const char *name) const;             /* From the form or the address */
  long   number(const char *name) const { return value(name).toInt(); }

  bool   begin(int status, const char *type, int64_t length, const String &more = String());
  bool   sendPage(const String &title, const String &body, int status = 200, int refresh = 0, bool hasMenu = true);
  bool   sendPage(const String &title, PageText &body);

private:
  bool   beginPage(const String &title, uint32_t length, int status, int refresh, bool hasMenu);
};

/* Pages for browsers of the 1990s: tables, no styles, no scripts */
void serveBrowser(Caller &caller);
