#include "site.h"
#include "assets.h"
#include "catalogue.h"
#include "clients.h"
#include "look.h"
#include "picture.h"
#include "protocol.h"
#include "settings.h"
#include "text.h"
#include "web.h"

#define PAGE_SIZE 15

/* ---------------------------------------------------------------- requests */

bool WebRequest::read() {

  String line;
  int length = 0;

  if (!caller.line(line, 1000, 15000))
    return false;

  method = fieldAt(line, 0, ' ');
  path = fieldAt(line, 1, ' ');

  int mark = path.indexOf('?');

  if (mark >= 0) {

    query = path.substring(mark + 1);
    path.remove(mark);
  }

  path = unescapeUrl(path, false);

  /* The first browsers send no headers at all, and wait for the page at once */
  if (fieldAt(line, 2, ' ').length() == 0)
    return true;

  while (caller.line(line, 1000, 15000) && line.length() > 0) {

    int colon = line.indexOf(':');
    String name = line.substring(0, max(colon, 0)), text = line.substring(colon + 1);

    name.toLowerCase();
    text.trim();

    if (name == "content-length")
      length = constrain(text.toInt(), 0L, 4000L);
    else if (name == "cookie")
      cookie = text;
    else if (name == "host")
      host = text;
  }

  while ((int)form.length() < length) {

    uint8_t data[128];
    int got = caller.read(data, min(length - (int)form.length(), (int)sizeof(data)), 10000);

    if (got <= 0)
      break;

    form.concat((const char *)data, got);
  }

  return true;
}

String WebRequest::value(const char *name) const {

  for (const String *text : { &form, &query }) {

    for (int i = 0; ; i++) {

      String part = fieldAt(*text, i, '&');

      if (part.length() == 0)
        break;

      int equals = part.indexOf('=');

      if (equals > 0 && part.substring(0, equals) == name)
        return unescapeUrl(part.substring(equals + 1), true);
    }
  }

  return "";
}

bool WebRequest::begin(int status, const char *type, int64_t length, const String &more) {

  String head = "HTTP/1.0 " + String(status) + (status == 200 ? " OK" : status == 302 ? " Found" : " Error") + "\r\nContent-Type: " + type + "\r\nConnection: close\r\n";

  if (length >= 0)
    head += "Content-Length: " + String((uint32_t)length) + "\r\n";

  return caller.print(head + more + "\r\n");
}

static const char TAIL[] = "</TD></TR></TABLE>\r\n</BODY></HTML>\r\n";

/* Everything in front of the text. length is that of the text. */
bool WebRequest::beginPage(const String &title, uint32_t length, int status, int refresh, bool hasMenu) {

  String name = encodeHtml(g_settings.name);
  String head = "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2//EN\">\r\n<HTML><HEAD><TITLE>" + encodeHtml(title) + " - " + name + "</TITLE>";

  if (refresh > 0)
    head += "<META HTTP-EQUIV=\"Refresh\" CONTENT=\"" + String(refresh) + "\">";

  head += "</HEAD>\r\n<BODY BGCOLOR=\"#FFFFFF\" TEXT=\"#000000\" LINK=\"#0000FF\" VLINK=\"#800080\">\r\n"
    "<TABLE WIDTH=600 BORDER=0 CELLPADDING=4 CELLSPACING=0>\r\n"
    "<TR><TD BGCOLOR=\"#000080\" WIDTH=44><IMG SRC=\"/logo.gif\" WIDTH=36 HEIGHT=36 BORDER=0 ALT=\"\"></TD>"
    "<TD BGCOLOR=\"#000080\"><FONT COLOR=\"#FFFFFF\" SIZE=5><B>" + name + "</B></FONT></TD></TR>\r\n";

  if (hasMenu)
    head += "<TR><TD BGCOLOR=\"#C0C0C0\" COLSPAN=2><A HREF=\"/\">Main Menu</A> | <A HREF=\"/search\">Search</A> | <A HREF=\"/sources\">Sources</A> | "
      "<A HREF=\"/ready\">Ready to Copy</A> | <A HREF=\"/client\">Get the Client</A> | <A HREF=\"/help\">Help</A></TD></TR>\r\n";

  head += "<TR><TD COLSPAN=2>\r\n<FONT SIZE=4 COLOR=\"#000080\"><B>" + encodeHtml(title) + "</B></FONT><BR>\r\n";

  return begin(status, "text/html", head.length() + length + sizeof(TAIL) - 1) && caller.print(head);
}

bool WebRequest::sendPage(const String &title, const String &body, int status, int refresh, bool hasMenu) {

  return beginPage(title, body.length(), status, refresh, hasMenu) && caller.print(body) && caller.print(TAIL);
}

bool WebRequest::sendPage(const String &title, PageText &body) {

  uint8_t buffer[512];
  int got;

  body.rewind();

  if (!beginPage(title, body.length(), 200, 0, true))
    return false;

  while ((got = body.read(buffer, sizeof(buffer))) > 0) {

    if (!caller.write(buffer, got))
      return false;
  }

  return caller.print(TAIL);
}

/* ---------------------------------------------------------------- lists */

static String anchor(const String &address, const String &text) {

  return "<A HREF=\"" + address + "\">" + text + "</A>";
}

static String sorry(const String &reason) {

  return "<P>" + encodeHtml(reason) + "</P>";
}

static String searchForm(const String &text) {

  return "<FORM ACTION=\"/search\" METHOD=GET><INPUT NAME=q SIZE=36 VALUE=\"" + encodeHtml(text) + "\"> <INPUT TYPE=SUBMIT VALUE=\"Search\"></FORM>\r\n";
}

/* A list of titles with a line for other orders and pages. address already has a question mark. */
static void addTitles(PageText &body, const Query &query, const String &address) {

  static const char *const orders[][2] = { { "title", "Name" }, { "oldest", "Oldest" }, { "newest", "Newest" }, { "random", "Random" } };
  String notices;
  bool hasMore = false;
  int count = 0;

  bool isGood = listTitles(query, [&](bool more, const String &notice) {

    hasMore = more;

    if (notice.length() > 0)
      notices += "<P><FONT COLOR=\"#800000\"><B>Note:</B> " + encodeHtml(notice) + "</FONT></P>";
  }, [&](const Item &item) {

    if (count++ == 0) {

      body += "<P><FONT SIZE=2>Order: ";

      for (auto &order : orders)
        body += (query.sort == order[0] ? "<B>" + String(order[1]) + "</B>" : anchor(address + "&amp;sort=" + order[0], order[1])) + " ";

      body += "</FONT></P>\r\n" + notices;
    }

    body += "<P>" + anchor("/item?id=" + String(item.id), "<B>" + encodeHtml(shorten(nameOf(item), 80)) + "</B>") + "<BR><FONT SIZE=2>";
    body += encodeHtml(item.source + (item.year > 0 ? ", " + String(item.year) : String()) + (item.platform.length() > 0 ? ", " + item.platform : String())) + "</FONT></P>\r\n";
  });

  if (count == 0) {

    body += isGood ? notices + sorry("Nothing was found.") : sorry("The website with the lists does not answer.");
    return;
  }

  body += "<P>";

  String here = address + "&amp;sort=" + escapeUrl(query.sort) + "&amp;p=";

  if (query.page > 1)
    body += anchor(here + (query.page - 1), "&lt; Previous") + " | ";

  body += "Page " + String(query.page);

  if (hasMore)
    body += " | " + anchor(here + (query.page + 1), "Next &gt;");

  body += "</P>";
}

static Query readQuery(const WebRequest &request) {

  Query query;

  query.text = request.value("q");
  query.category = request.value("cat");
  query.source = request.value("src");
  query.sort = request.value("sort");
  query.page = constrain(request.number("p"), 1L, 5000L);
  query.size = PAGE_SIZE;

  return query;
}

static void homePage(WebRequest &request) {

  String body = "<P>Software, drivers and magazines for the PC you already own.</P>" + searchForm("") + "<TABLE WIDTH=590 BORDER=0 CELLPADDING=3>";
  int count = 0;

  for (const CategoryInfo &category : CATEGORIES) {

    if (count++ % 2 == 0)
      body += "<TR VALIGN=TOP>";

    body += "<TD WIDTH=295>" + anchor(String("/search?cat=") + category.id, "<B>" + encodeHtml(category.name) + "</B>") + "<BR><FONT SIZE=2>" + encodeHtml(category.text) + "</FONT></TD>";

    if (count % 2 == 0)
      body += "</TR>\r\n";
  }

  request.sendPage("Main Menu", body + "</TABLE>");
}

static void searchPage(WebRequest &request) {

  Query query = readQuery(request);
  PageText body(searchForm(query.text));
  String title = "Search";

  if (query.text.length() > 0 || query.category.length() > 0 || query.sort == "random") {

    for (const CategoryInfo &category : CATEGORIES) {

      if (query.category == category.id)
        title = category.name;
    }

    addTitles(body, query, "/search?q=" + escapeUrl(query.text) + "&amp;cat=" + escapeUrl(query.category) + "&amp;src=" + escapeUrl(query.source));
  }

  request.sendPage(title, body);
}

static void sourcesPage(WebRequest &request) {

  String body;

  for (const SourceInfo &source : SOURCES)
    body += "<P>" + anchor(String("/browse?src=") + source.id, "<B>" + encodeHtml(source.name) + "</B>") + "<BR>" + encodeHtml(source.text) + "</P>\r\n";

  request.sendPage("Software sources", body);
}

static void browsePage(WebRequest &request) {

  Query query = readQuery(request);
  String title = query.source;
  PageText body;
  int count = 0;

  query.node = query.category;
  query.category = "";

  for (const SourceInfo &source : SOURCES) {

    if (query.source == source.id)
      title = source.name;
  }

  /* Folder lists can be long, so they are only on the first page */
  if (query.page == 1) {

    bool isGood = listSections(query.source, query.node, [&](const String &id, const String &name, const String &text, bool) {

      if (count++ < 300)
        body += anchor("/browse?src=" + escapeUrl(query.source) + "&amp;cat=" + escapeUrl(id), encodeHtml(name)) + " <FONT SIZE=2>" + encodeHtml(shorten(text, 60)) + "</FONT><BR>\r\n";
    });

    if (!isGood)
      body += sorry("The list of sections could not be loaded.");

    if (count > 300)
      body += "<P><FONT SIZE=2>" + String(count - 300) + " more sections are not shown.</FONT></P>";
  }

  if (query.node.length() > 0) {

    title += ": " + simplify(query.node);
    body += count > 0 ? "<HR>" : "";
    addTitles(body, query, "/browse?src=" + escapeUrl(query.source) + "&amp;cat=" + escapeUrl(query.node));
  }

  request.sendPage(title, body);
}

/* ---------------------------------------------------------------- one title */

static void itemPage(WebRequest &request) {

  uint32_t id = strtoul(request.value("id").c_str(), NULL, 10);
  LineFile file;
  PageText body("<TABLE BORDER=0 CELLPADDING=2 WIDTH=590><TR VALIGN=TOP><TD>");
  String line, error, title, node;
  int pictures = 0, count = 0;

  if (!openDetails(id, file, error)) {

    request.sendPage("Sorry", sorry(error), 404);
    return;
  }

  while (file.next(line)) {

    String name = fieldAt(line, 1), value = fieldAt(line, 2);

    if (line.startsWith("P\t")) {

      pictures++;
    } else if (line.startsWith("F\t")) {

      if (name == "Title")
        title = value;
      else if (name == "Browse")
        node = value;
      else if (name != "Pictures")
        body += "<B>" + encodeHtml(name) + ":</B> " + encodeHtml(value) + "<BR>\r\n";
    }
  }

  if (node.length() > 0)
    body += "<P>" + anchor("/browse?src=" + escapeUrl(node.substring(0, node.indexOf(':'))) + "&amp;cat=" + escapeUrl(node.substring(node.indexOf(':') + 1)), "<B>Open this collection</B>") + "</P>";

  body += "</TD>";

  if (pictures > 0)
    body += "<TD WIDTH=210 ALIGN=RIGHT>" + anchor("/shot?id=" + String(id) + "&amp;n=0", "<IMG SRC=\"/img.gif?id=" + String(id) + "&amp;n=0&amp;w=200&amp;h=150\" ALT=\"Screenshot\" BORDER=1>")
      + "<BR><FONT SIZE=2>" + pictures + " picture(s)</FONT></TD>";

  body += "</TR></TABLE>";

  /* The files come in front of the description, wherever they are in the record, so it is read again for each */
  if (openDetails(id, file, error)) {

    while (file.next(line) && count < 60) {

      if (!line.startsWith("S\t"))
        continue;

      if (count == 0)
        body += "<HR><TABLE BORDER=1 CELLPADDING=3 CELLSPACING=0 WIDTH=590><TR><TH ALIGN=LEFT>File</TH><TH>Size</TH><TH>&nbsp;</TH></TR>\r\n";

      body += "<TR><TD>" + encodeHtml(shorten(fieldAt(line, 3), 60)) + "</TD><TD ALIGN=RIGHT NOWRAP>" + sizeText(strtoul(fieldAt(line, 2).c_str(), NULL, 10)) + "&nbsp;</TD><TD ALIGN=CENTER>";

      /* A form, because starting a download changes something on the server */
      body += fieldAt(line, 1) == "1"
        ? "<FORM ACTION=\"/get\" METHOD=POST><INPUT TYPE=HIDDEN NAME=id VALUE=" + String(id) + "><INPUT TYPE=HIDDEN NAME=f VALUE=" + count + "><INPUT TYPE=SUBMIT VALUE=\"Get\"></FORM>"
        : String("<FONT SIZE=2>Not available</FONT>");
      body += "</TD></TR>\r\n";
      count++;
    }

    if (count > 0)
      body += "</TABLE>";
  }

  body += "<HR><P>";

  if (openDetails(id, file, error)) {

    uint32_t from = body.length();

    while (file.next(line) && body.length() - from < 8000) {

      if (line.startsWith("D\t"))
        body += encodeHtml(line.substring(2)) + "<BR>\r\n";
    }
  }

  file.close();
  body += "</P>";
  request.sendPage(title, body);
}

static void shotPage(WebRequest &request) {

  uint32_t id = strtoul(request.value("id").c_str(), NULL, 10);
  int number = max(request.number("n"), 0L), count = 0;
  String address, error, here = "/shot?id=" + String(id) + "&amp;n=";

  if (!findPicture(id, number, address, count, error)) {

    request.sendPage("Sorry", sorry(error), 404);
    return;
  }

  String body = "<CENTER><IMG SRC=\"/img.gif?id=" + String(id) + "&amp;n=" + number + "&amp;w=590&amp;h=440\" ALT=\"Picture\"><BR>";

  if (number > 0)
    body += anchor(here + (number - 1), "&lt; Previous") + " | ";

  body += "Picture " + String(number + 1) + " of " + count + " | " + anchor("/item?id=" + String(id), "Back to title");

  if (number < count - 1)
    body += " | " + anchor(here + (number + 1), "Next &gt;");

  request.sendPage("Pictures", body + "</CENTER>");
}

static void imageFile(WebRequest &request) {

  Picture picture;
  String address, error;
  int count;

  if (!findPicture(strtoul(request.value("id").c_str(), NULL, 10), request.number("n"), address, count, error)
    || !makePicture(address, constrain(request.number("w"), 16L, 800L), constrain(request.number("h"), 16L, 600L), 256, picture, error)) {

    request.begin(404, "text/plain", 0);
    return;
  }

  request.begin(200, "image/gif", -1);
  sendGif(picture, [&](const uint8_t *data, int length) { return request.caller.write(data, length); });
}

/* ---------------------------------------------------------------- downloads */

static void sendJob(WebRequest &request, uint32_t id, int page) {

  const int perPage = 100;
  JobInfo job;
  String here = "/job?id=" + String(id);

  if (!getJob(id, job)) {

    request.sendPage("Sorry", sorry("That download no longer exists."), 404);
    return;
  }

  if (job.state == JOB_WAITING || job.state == JOB_BUSY) {

    String body = "<P>" + encodeHtml(job.message) + "...</P><TABLE BORDER=1 CELLSPACING=0 CELLPADDING=0 WIDTH=400><TR><TD BGCOLOR=\"#000080\" WIDTH=" + String(max(4, job.percent * 4))
      + ">&nbsp;</TD><TD BGCOLOR=\"#C0C0C0\">&nbsp;</TD></TR></TABLE><P>" + job.percent + "%</P><P>" + anchor(here, "<B>Check again</B>") + "</P>";

    /* The first answer may belong to a form, which must not be sent again */
    request.sendPage(job.title, body, 200, request.method == "GET" ? 5 : 0);
    return;
  }

  if (job.state == JOB_FAILED) {

    request.sendPage(job.title, sorry(job.message) + "<P>" + anchor("/item?id=" + String(job.item), "Back to title") + "</P>");
    return;
  }

  PageText body;

  body += "<P>Original file: " + anchor("/file/" + String(id) + "/0/" + escapeUrl(dosName(job.name)), "<B>" + encodeHtml(job.name) + "</B>") + " " + sizeText(job.size)
    + "<BR><FONT SIZE=2>" + encodeHtml(job.message) + ". Not checked for viruses.</FONT></P><P>" + anchor("/look?id=" + String(id), "<B>Look inside</B>")
    + " <FONT SIZE=2>Open folders and archives, and read files, without copying them.</FONT></P>";

  LineFile file;

  if (job.files > 0 && file.open(jobFolder(id) + "/FILES.TXT")) {

    String line;
    int number = 0, first = (max(page, 1) - 1) * perPage;

    body += "<P><B>" + String(job.files) + " extracted files</B></P><TABLE BORDER=0 CELLPADDING=1 WIDTH=590>";

    while (file.next(line) && number < first + perPage) {

      if (number++ < first)
        continue;

      String name = fieldAt(line, 4);

      body += "<TR><TD>" + anchor("/file/" + String(id) + "/" + fieldAt(line, 0) + "/" + escapeUrl(leafOf(name)), encodeHtml(name)) + "</TD><TD ALIGN=RIGHT>"
        + sizeText(strtoul(fieldAt(line, 1).c_str(), NULL, 10)) + "</TD></TR>\r\n";
    }

    body += "</TABLE><P>";

    if (page > 1)
      body += anchor(here + "&amp;p=" + (page - 1), "&lt; Previous") + " ";

    if (first + perPage < job.files)
      body += anchor(here + "&amp;p=" + (max(page, 1) + 1), "Next &gt;");

    body += "</P>";
  }

  body += "<P>" + anchor("/item?id=" + String(job.item), "Back to title") + "</P>";
  request.sendPage(job.title, body);
}

static void getPage(WebRequest &request) {

  String error;
  uint32_t job = 0;

  if (request.method == "POST")
    job = enqueueJob(strtoul(request.value("id").c_str(), NULL, 10), request.number("f"), error);

  if (job != 0)
    sendJob(request, job, 1);
  else
    request.sendPage("Sorry", sorry(error), 404);
}

static void readyPage(WebRequest &request) {

  PageText body("<P>These files are already on the server and copy at network speed.</P>");
  int count = 0;

  listJobs([&](const JobInfo &job) {

    body += anchor("/job?id=" + String(job.id), encodeHtml(job.title)) + " <FONT SIZE=2>" + encodeHtml(shorten(job.name, 40)) + " " + sizeText(job.size) + "</FONT><BR>\r\n";

    return ++count < 100;
  });

  if (count > 0)
    request.sendPage("Ready to copy", body);
  else
    request.sendPage("Ready to copy", sorry("Nothing yet. Find a title and press Get."));
}

static void lookPage(WebRequest &request) {

  uint32_t id = strtoul(request.value("id").c_str(), NULL, 10);
  int page = max(request.number("p"), 1L);
  LookPage found;
  Spool rows;
  String line, error, place = request.value("at"), here = "/look?id=" + String(id) + "&amp;at=";

  if (!lookInside(id, place, page, found, rows, error)) {

    request.sendPage("Sorry", sorry(error), 404);
    return;
  }

  PageText body("<P>" + (found.hasParent ? anchor(here + found.parent, "<B>One level up</B>") : anchor("/job?id=" + String(id), "<B>Back to the download</B>")) + "</P><TABLE BORDER=0 CELLPADDING=1 WIDTH=590>");

  rows.rewind();

  while (rows.next(line)) {

    char kind = line[0];
    String at = fieldAt(line, 1), name = fieldAt(line, 3);
    bool isOpened = kind == 'D' || kind == 'A';

    body += "<TR><TD>" + anchor((isOpened ? here : "/read?id=" + String(id) + "&amp;at=") + at, isOpened ? "<B>" + encodeHtml(name) + "</B>" : encodeHtml(name)) + "</TD><TD ALIGN=RIGHT>"
      + (kind == 'D' ? String("folder") : sizeText(strtoul(fieldAt(line, 2).c_str(), NULL, 10))) + "</TD><TD>"
      + (kind == 'D' ? String("&nbsp;") : anchor("/file/" + String(id) + "/" + at + "/" + escapeUrl(dosName(name)), "copy")) + "</TD></TR>\r\n";
  }

  body += "</TABLE><P>";

  if (page > 1)
    body += anchor(here + place + "&amp;p=" + (page - 1), "&lt; Previous") + " ";

  if (found.hasMore)
    body += anchor(here + place + "&amp;p=" + (page + 1), "Next &gt;");

  body += "</P>";
  request.sendPage(found.title, body);
}

static void readPage(WebRequest &request) {

  uint32_t id = strtoul(request.value("id").c_str(), NULL, 10);
  int page = max(request.number("p"), 1L);
  LookText found;
  Spool lines;
  PageText body("<PRE>");
  String line, error, place = request.value("at"), here = "/read?id=" + String(id) + "&amp;at=" + place + "&amp;p=";

  if (!readInside(id, place, page, found, lines, error)) {

    request.sendPage("Sorry", sorry(error), 404);
    return;
  }

  lines.rewind();

  while (lines.next(line)) {

    /* Boxes and shades have no counterpart in the character set of the page */
    for (unsigned i = 0; i < line.length(); i++) {

      uint8_t c = line[i];

      if (c >= 0x80)
        line[i] = c >= 0xB0 && c <= 0xDF ? (c == 0xC4 || c == 0xCD ? '-' : c == 0xB3 || c == 0xBA ? '|' : c == 0xDB || c <= 0xB2 ? '#' : '+') : fromOem(c);
    }

    body += encodeHtml(line) + "\r\n";
  }

  body += "</PRE><P>";

  if (page > 1)
    body += anchor(here + (page - 1), "&lt; Previous") + " ";

  if (found.hasMore)
    body += anchor(here + (page + 1), "Next &gt;");

  body += "</P>";
  request.sendPage(found.name, body);
}

/* /file/job/place/NAME: the name is only there because old browsers save by it */
static void sendFile(WebRequest &request) {

  Entry entry;
  Range range;
  String error;

  if (!findInside(strtoul(fieldAt(request.path, 2, '/').c_str(), NULL, 10), fieldAt(request.path, 3, '/'), entry, range, error)) {

    request.sendPage("Sorry", sorry(error), 404);
    return;
  }

  if (request.begin(200, "application/octet-stream", range.length) && request.method != "HEAD")
    sendRange(request.caller, range, 0);
}

/* ---------------------------------------------------------------- the client */

static void clientPage(WebRequest &request) {

  String body = "<P>The client adds a download queue, resuming, installation with directories, and a library of what you have copied.</P>";

  for (const ClientFile *file : CLIENT_FILES)
    body += anchor(String("/client/") + file->name, "<B>" + String(file->name) + "</B>") + " " + sizeText(file->size) + "<BR>\r\n";

  body += "<P>RETRO16.EXE is for Windows 3.1, RETRO32.EXE for Windows 95 and later. For DOS, save RETRO.EXE and RETRONET.BAT in C:\\RETRONET. There is no installer.</P>";
  body += "<P>When it asks for the server, enter <B>" + homeAddress() + "</B>, or <B>COM1</B> if this computer has a serial cable to the server. "
    "The program for DOS needs the cable, or a modem.</P>";

  request.sendPage("PC RetroNET client", body);
}

static void clientFile(WebRequest &request) {

  String name = request.path.substring(8);

  for (const ClientFile *file : CLIENT_FILES) {

    if (name.equalsIgnoreCase(file->name)) {

      if (request.begin(200, "application/octet-stream", file->size) && request.method != "HEAD")
        request.caller.write(file->data, file->size);

      return;
    }
  }

  request.sendPage("Sorry", sorry("That file does not exist."), 404);
}

static void helpPage(WebRequest &request) {

  request.sendPage("How it works",
    "<P>Pick a title and press Get. The server fetches it from the Internet and unpacks ZIP files. Your computer then copies plain files over the local network, "
    "so it needs no Internet access and no unpacking tools.</P>"
    "<P>This small server has no virus scanner. Old software sometimes carries old viruses.</P>"
    "<P>Archives of other kinds, such as ARJ and LZH, arrive as they are.</P>"
    "<P>The client programs are more comfortable than these pages: " + anchor("/client", "get one here") + ".</P>");
}

/* ---------------------------------------------------------------- access */

/* What a browser shows after signing on. It changes with every start of the server. */
static String accessMark() {

  static const uint32_t secret = esp_random(), other = esp_random();

  return String(checksum(g_settings.code.c_str(), g_settings.code.length(), secret), HEX) + String(otherHash(g_settings.code + other), HEX);
}

static bool hasAccess(WebRequest &request) {

  String mark = "rnaccess=" + accessMark();

  if (g_settings.code.length() == 0 || request.cookie.indexOf(mark) >= 0)
    return true;

  if (request.method == "POST" && request.value("code").length() > 0) {

    if (request.value("code") == g_settings.code) {

      request.begin(302, "text/html", 0, "Location: /\r\nSet-Cookie: " + mark + "; path=/\r\n");
      return false;
    }

    delay(1500);
  }

  request.sendPage("Access code", "<FORM ACTION=\"/signon\" METHOD=POST>This server asks for a code: <INPUT TYPE=PASSWORD NAME=code SIZE=20> <INPUT TYPE=SUBMIT VALUE=\"Enter\"></FORM>", 200, 0, false);

  return false;
}

void serveBrowser(Caller &caller) {

  static const struct { const char *path; void (*page)(WebRequest &request); } pages[] = {
    { "/", homePage }, { "/signon", homePage }, { "/search", searchPage }, { "/sources", sourcesPage }, { "/browse", browsePage }, { "/item", itemPage }, { "/shot", shotPage },
    { "/img.gif", imageFile }, { "/get", getPage }, { "/ready", readyPage }, { "/look", lookPage }, { "/read", readPage }, { "/client", clientPage }, { "/help", helpPage }
  };
  WebRequest request = { caller };

  if (!request.read())
    return;

  if (request.path == "/logo.gif") {

    if (request.begin(200, "image/gif", sizeof(LOGO)))
      caller.write(LOGO, sizeof(LOGO));

    return;
  }

  if (!hasAccess(request))
    return;

  for (auto &one : pages) {

    if (request.path == one.path) {

      one.page(request);
      return;
    }
  }

  if (request.path == "/job")
    sendJob(request, strtoul(request.value("id").c_str(), NULL, 10), request.number("p"));
  else if (request.path.startsWith("/file/"))
    sendFile(request);
  else if (request.path.startsWith("/client/"))
    clientFile(request);
  else
    request.sendPage("Page not found", "<P>" + anchor("/", "Return to the main menu") + "</P>", 404);
}
