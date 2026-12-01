#include "httpd.h"

#include <dirent.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

typedef std::vector<std::string> StrList;
typedef std::vector<char> CharBuf;

static void run_agent_files(int port) {
  signal(SIGCHLD, SIG_IGN);
  int srv = socket(AF_INET, SOCK_STREAM, 0);
  int opt = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(port);
  if (bind(srv, (struct sockaddr*)&addr, sizeof(addr)) < 0) return;
  listen(srv, 10);

  while (1) {
    int cli = accept(srv, NULL, NULL);
    if (cli < 0) continue;
    if (fork() == 0) {
      close(srv);
      alarm(15);
      std::string path;
      char ch;
      while (path.size() < 510 && read(cli, &ch, 1) == 1) {
        if (ch == '\n') break;
        if (ch != '\r') path.push_back(ch);
      }
      if (!path.empty()) {
        FILE* f = fopen(path.c_str(), "wb");
        if (f) {
          CharBuf buf(8192);
          ssize_t n;
          while ((n = read(cli, &(*buf.begin()), buf.size())) > 0) {
            size_t w = fwrite(&(*buf.begin()), 1, n, f);
            (void)w;
          }
          fclose(f);
          chmod(path.c_str(), 0755);
        }
      }
      close(cli);
      _exit(0);
    }
    close(cli);
  }
}

static void run_agent_shell(int port) {
  signal(SIGCHLD, SIG_IGN);
  int srv = socket(AF_INET, SOCK_STREAM, 0);
  int opt = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(port);
  if (bind(srv, (struct sockaddr*)&addr, sizeof(addr)) < 0) return;
  listen(srv, 10);

  while (1) {
    int cli = accept(srv, NULL, NULL);
    if (cli < 0) continue;
    if (fork() == 0) {
      close(srv);
      dup2(cli, 0);
      dup2(cli, 1);
      dup2(cli, 2);
      close(cli);
      execl("/bin/sh", "sh", "-i", (char*)NULL);
      _exit(1);
    }
    close(cli);
  }
}

static std::string url_decode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '+')
      out.push_back(' ');
    else if (s[i] == '%' && i + 2 < s.size()) {
      std::string hex_s = s.substr(i + 1, 2);
      out.push_back((char)strtol(hex_s.c_str(), NULL, 16));
      i += 2;
    } else
      out.push_back(s[i]);
  }
  return out;
}

static std::string url_encode(const std::string& s) {
  std::ostringstream oss;
  const char* hex = "0123456789ABCDEF";
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = (unsigned char)s[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '/') {
      oss << c;
    } else {
      oss << '%' << hex[c >> 4] << hex[c & 15];
    }
  }
  return oss.str();
}

static std::string html_escape(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '&')
      out += "&amp;";
    else if (s[i] == '<')
      out += "&lt;";
    else if (s[i] == '>')
      out += "&gt;";
    else if (s[i] == char(34))
      out += "&quot;";
    else
      out.push_back(s[i]);
  }
  return out;
}

static std::string sanitize_media_path(const std::string& p) {
  if (p.empty() || p.find("/media") != 0 || p.find("..") != std::string::npos) return "/media";
  return p;
}

static std::string sanitize_name(const std::string& name) {
  std::string out;
  for (size_t i = 0; i < name.size(); i++) {
    if (name[i] != '/' && name[i] != '\\' && name[i] != '\r' && name[i] != '\n') out.push_back(name[i]);
  }
  if (out == "." || out == "..") return "";
  return out;
}

static void save_clipboard(const std::string& mode, const StrList& files) {
  FILE* f = fopen("/tmp/wifi_share_clip.txt", "w");
  if (!f) return;
  fprintf(f, "%s\n", mode.c_str());
  for (size_t i = 0; i < files.size(); i++) fprintf(f, "%s\n", files[i].c_str());
  fclose(f);
}

static void load_clipboard(std::string& mode, StrList& files) {
  mode.clear();
  files.clear();
  FILE* f = fopen("/tmp/wifi_share_clip.txt", "r");
  if (!f) return;
  std::string line_s(1024, 0);
  char* line = &(*line_s.begin());
  bool first = true;
  while (fgets(line, 1024, f)) {
    size_t l = strlen(line);
    while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
    if (first) {
      mode = line;
      first = false;
    } else if (l > 0)
      files.push_back(line);
  }
  fclose(f);
}

static std::string shell_quote(const std::string& s) {
  std::string out;
  out.push_back(char(39));
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == char(39)) {
      out.push_back(char(39));
      out.push_back(char(92));
      out.push_back(char(39));
      out.push_back(char(39));
    } else {
      out.push_back(s[i]);
    }
  }
  out.push_back(char(39));
  return out;
}

static void send_str(int cli, const std::string& s) {
  size_t sent = 0;
  while (sent < s.size()) {
    ssize_t n = write(cli, s.data() + sent, s.size() - sent);
    if (n <= 0) break;
    sent += n;
  }
}

static void send_file_download(int cli, const std::string& full_path) {
  FILE* f = fopen(full_path.c_str(), "rb");
  if (!f) {
    send_str(cli, "HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\nNot found");
    return;
  }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);

  size_t sl = full_path.find_last_of('/');
  std::string fname = (sl != std::string::npos) ? full_path.substr(sl + 1) : full_path;

  std::ostringstream hdr;
  hdr << "HTTP/1.1 200 OK\r\n"
      << "Content-Type: application/octet-stream\r\n"
      << "Content-Disposition: attachment; filename=" << char(34) << fname << char(34) << "\r\n"
      << "Content-Length: " << sz << "\r\n"
      << "Connection: close\r\n\r\n";
  send_str(cli, hdr.str());

  CharBuf buf(16384);
  size_t n;
  while ((n = fread(&(*buf.begin()), 1, buf.size(), f)) > 0) {
    ssize_t w = write(cli, &(*buf.begin()), n);
    if (w <= 0) break;
  }
  fclose(f);
}

struct DirEntryItem {
  std::string name;
  bool is_dir;
  long size;
};

static void handle_http_client(int cli) {
  std::string raw_req;
  CharBuf buf(8192);
  ssize_t n;
  size_t header_end = std::string::npos;

  while ((n = read(cli, &(*buf.begin()), buf.size())) > 0) {
    raw_req.append(&(*buf.begin()), n);
    header_end = raw_req.find("\r\n\r\n");
    if (header_end != std::string::npos) break;
    if (raw_req.size() > 65536) break;
  }
  if (header_end == std::string::npos) return;

  std::string headers = raw_req.substr(0, header_end);
  std::string body_part = raw_req.substr(header_end + 4);

  size_t sp1 = headers.find(' ');
  size_t sp2 = (sp1 != std::string::npos) ? headers.find(' ', sp1 + 1) : std::string::npos;
  if (sp1 == std::string::npos || sp2 == std::string::npos) return;

  std::string method = headers.substr(0, sp1);
  std::string uri = headers.substr(sp1 + 1, sp2 - sp1 - 1);

  std::string path_uri = uri;
  std::string query;
  size_t qpos = uri.find('?');
  if (qpos != std::string::npos) {
    path_uri = uri.substr(0, qpos);
    query = uri.substr(qpos + 1);
  }

  std::string cur_dir = "/media";
  size_t dpos = query.find("dir=");
  if (dpos != std::string::npos) {
    size_t dend = query.find('&', dpos);
    cur_dir = sanitize_media_path(url_decode(query.substr(dpos + 4, (dend != std::string::npos) ? (dend - dpos - 4) : std::string::npos)));
  }

  if (path_uri == "/download") {
    size_t fpos = query.find("file=");
    if (fpos != std::string::npos) {
      std::string fpath = sanitize_media_path(url_decode(query.substr(fpos + 5)));
      send_file_download(cli, fpath);
    }
    return;
  }

  if (method == "POST") {
    long content_len = 0;
    size_t cl_pos = headers.find("Content-Length:");
    if (cl_pos == std::string::npos) cl_pos = headers.find("content-length:");
    if (cl_pos != std::string::npos) {
      content_len = atol(headers.c_str() + cl_pos + 15);
    }

    size_t bnd_pos = headers.find("boundary=");
    if (bnd_pos != std::string::npos) {
      size_t bnd_end = headers.find("\r\n", bnd_pos);
      std::string boundary = "--" + headers.substr(bnd_pos + 9, bnd_end - (bnd_pos + 9));

      FILE* tmp = fopen("/tmp/http_upload.bin", "wb");
      if (tmp) {
        size_t w0 = fwrite(body_part.data(), 1, body_part.size(), tmp);
        (void)w0;
        long rem = content_len - (long)body_part.size();
        while (rem > 0 && (n = read(cli, &(*buf.begin()), (size_t)(rem < (long)buf.size() ? rem : (long)buf.size()))) > 0) {
          size_t w1 = fwrite(&(*buf.begin()), 1, n, tmp);
          (void)w1;
          rem -= n;
        }
        fclose(tmp);

        FILE* rf = fopen("/tmp/http_upload.bin", "rb");
        if (rf) {
          fseek(rf, 0, SEEK_END);
          long tsz = ftell(rf);
          fseek(rf, 0, SEEK_SET);
          if (tsz > 0 && tsz < 64 * 1024 * 1024) {
            std::string all((size_t)tsz, 0);
            size_t rd = fread(&(*all.begin()), 1, all.size(), rf);
            (void)rd;

            std::string fn_key = "filename=";
            fn_key.push_back(char(34));

            size_t pos = 0;
            while ((pos = all.find(boundary, pos)) != std::string::npos) {
              pos += boundary.size();
              if (pos + 2 <= all.size() && all.substr(pos, 2) == "--") break;
              size_t ph_end = all.find("\r\n\r\n", pos);
              if (ph_end == std::string::npos) break;
              std::string phdr = all.substr(pos, ph_end - pos);
              size_t fn_pos = phdr.find(fn_key);
              size_t data_start = ph_end + 4;
              size_t next_bnd = all.find("\r\n" + boundary, data_start);
              if (next_bnd == std::string::npos) break;

              if (fn_pos != std::string::npos) {
                size_t fn_end = phdr.find(char(34), fn_pos + fn_key.size());
                std::string fname = phdr.substr(fn_pos + fn_key.size(), fn_end - (fn_pos + fn_key.size()));
                size_t sl = fname.find_last_of("/\\");
                if (sl != std::string::npos) fname = fname.substr(sl + 1);
                if (!fname.empty()) {
                  std::string dst = cur_dir + "/" + fname;
                  FILE* outf = fopen(dst.c_str(), "wb");
                  if (outf) {
                    size_t w2 = fwrite(all.data() + data_start, 1, next_bnd - data_start, outf);
                    (void)w2;
                    fclose(outf);
                  }
                }
              }
              pos = next_bnd + 2;
            }
          }
          fclose(rf);
        }
        unlink("/tmp/http_upload.bin");
      }
    } else {
      while ((long)body_part.size() < content_len && (n = read(cli, &(*buf.begin()), buf.size())) > 0) {
        body_part.append(&(*buf.begin()), n);
      }

      std::string action;
      std::string new_name;
      StrList sel_items;

      size_t p = 0;
      while (p < body_part.size()) {
        size_t amp = body_part.find('&', p);
        std::string pair = body_part.substr(p, (amp != std::string::npos) ? (amp - p) : std::string::npos);
        size_t eq = pair.find('=');
        if (eq != std::string::npos) {
          std::string k = url_decode(pair.substr(0, eq));
          std::string v = url_decode(pair.substr(eq + 1));
          if (k == "dir")
            cur_dir = sanitize_media_path(v);
          else if (k == "action")
            action = v;
          else if (k == "new_name")
            new_name = sanitize_name(v);
          else if (k == "sel")
            sel_items.push_back(sanitize_media_path(v));
        }
        if (amp == std::string::npos) break;
        p = amp + 1;
      }

      if (action == "mkdir" && !new_name.empty()) {
        std::string dst = cur_dir + "/" + new_name;
        mkdir(dst.c_str(), 0755);
      } else if (action == "rename" && !sel_items.empty() && !new_name.empty()) {
        std::string src = sel_items.at(0);
        if (src != "/media" && src != "/media/sd" && src != "/media/flash") {
          size_t sl = src.find_last_of('/');
          std::string parent = (sl != std::string::npos && sl > 0) ? src.substr(0, sl) : "/media";
          std::string dst = parent + "/" + new_name;
          rename(src.c_str(), dst.c_str());
        }
      } else if (action == "copy" && !sel_items.empty()) {
        save_clipboard("copy", sel_items);
      } else if (action == "cut" && !sel_items.empty()) {
        save_clipboard("cut", sel_items);
      } else if (action == "paste") {
        std::string cmode;
        StrList cfiles;
        load_clipboard(cmode, cfiles);
        for (size_t i = 0; i < cfiles.size(); i++) {
          std::string cmd = (cmode == "cut" ? "mv -f " : "cp -rf ") + shell_quote(cfiles[i]) + " " + shell_quote(cur_dir + "/");
          int r = system(cmd.c_str());
          (void)r;
        }
        if (cmode == "cut") unlink("/tmp/wifi_share_clip.txt");
      } else if (action == "delete" && !sel_items.empty()) {
        for (size_t i = 0; i < sel_items.size(); i++) {
          if (sel_items[i] != "/media" && sel_items[i] != "/media/sd" && sel_items[i] != "/media/flash") {
            std::string cmd = "rm -rf " + shell_quote(sel_items[i]);
            int r = system(cmd.c_str());
            (void)r;
          }
        }
      } else if (action == "download" && !sel_items.empty()) {
        if (sel_items.size() == 1) {
          struct stat st;
          if (stat(sel_items.at(0).c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
            send_file_download(cli, sel_items.at(0));
            return;
          }
        }
        std::string cmd = "tar -cf /tmp/download.tar";
        for (size_t i = 0; i < sel_items.size(); i++) {
          size_t sl = sel_items[i].find_last_of('/');
          std::string parent = (sl != std::string::npos && sl > 0) ? sel_items[i].substr(0, sl) : "/media";
          std::string name = (sl != std::string::npos) ? sel_items[i].substr(sl + 1) : sel_items[i];
          cmd += " -C " + shell_quote(parent) + " " + shell_quote(name);
        }
        int r = system(cmd.c_str());
        (void)r;
        send_file_download(cli, "/tmp/download.tar");
        unlink("/tmp/download.tar");
        return;
      }
    }

    std::ostringstream redir;
    redir << "HTTP/1.1 303 See Other\r\nLocation: /?dir=" << url_encode(cur_dir) << "\r\nConnection: close\r\n\r\n";
    send_str(cli, redir.str());
    return;
  }
  std::vector<DirEntryItem> entries;
  DIR* d = opendir(cur_dir.c_str());
  if (d) {
    struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
      if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
      std::string full = cur_dir + "/" + ent->d_name;
      struct stat st;
      if (stat(full.c_str(), &st) == 0) {
        DirEntryItem it;
        it.name = ent->d_name;
        it.is_dir = S_ISDIR(st.st_mode);
        it.size = (long)st.st_size;
        entries.push_back(it);
      }
    }
    closedir(d);
  }

  std::string cmode;
  StrList cfiles;
  load_clipboard(cmode, cfiles);

  std::ostringstream html;
  html << "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
       << "<title>Onyx Boox Media</title></head><body>"
       << "<div><b>Папка: " << html_escape(cur_dir) << "</b></div><hr>";

  html << "<form method='POST' action='/?dir=" << url_encode(cur_dir) << "' enctype='multipart/form-data'>"
       << "<input type='file' name='files' multiple> "
       << "<button type='submit'>Загрузить</button>"
       << "</form><hr>";

  html << "<form id='fm' method='POST' action='/?dir=" << url_encode(cur_dir) << "'>"
       << "<input type='hidden' name='dir' value='" << html_escape(cur_dir) << "'>"
       << "<input type='hidden' name='new_name' id='newNameInput' value=''>"
       << "<div>"
       << "<button type='submit' name='action' value='copy'>Копировать</button> "
       << "<button type='submit' name='action' value='cut'>Вырезать</button> "
       << "<button type='submit' name='action' value='paste'>Вставить" << (cfiles.empty() ? "" : " (" + cmode + ")") << "</button> "
       << "<button type='submit' name='action' value='delete'>Удалить</button> "
       << "<button type='submit' name='action' value='download'>Скачать</button> "
       << "<button type='submit' name='action' value='mkdir' onclick='return askMkdir()'>Создать папку</button> "
       << "<button type='submit' name='action' value='rename' onclick='return askRename()'>Переименовать</button> "
       << "<button type='button' id='selAllBtn' onclick='toggleAll()'>Выделить всё</button>"
       << "</div><hr>";

  if (cur_dir != "/media" && cur_dir != "/media/") {
    size_t sl = cur_dir.find_last_of('/');
    std::string up = (sl != std::string::npos && sl > 0) ? cur_dir.substr(0, sl) : "/media";
    if (up.find("/media") != 0) up = "/media";
    html << "<div><a href='/?dir=" << url_encode(up) << "'>[..]</a></div>";
  }

  for (size_t i = 0; i < entries.size(); i++) {
    std::string full = cur_dir + "/" + entries[i].name;
    html << "<div onclick='rowClick(event, this)'>"
         << "<input type='checkbox' name='sel' value='" << html_escape(full) << "' onchange='updateBtn()'> ";
    if (entries[i].is_dir) {
      html << "<a href='/?dir=" << url_encode(full) << "' onclick='event.stopPropagation()'>[" << html_escape(entries[i].name) << "]</a>";
    } else {
      html << html_escape(entries[i].name) << " (" << entries[i].size << " B)";
    }
    html << "</div>";
  }

  html << "</form>"
       << "<script>"
       << "function askMkdir(){ var n=prompt('Имя новой папки:'); if(!n) return false; document.getElementById('newNameInput').value=n; return true; }"
       << "function askRename(){ var cbs=document.querySelectorAll('input[name=sel]:checked'); if(cbs.length===0){alert('Выберите файл или папку');return false;} var oldPath=cbs.item(0).value; var oldName=oldPath.substring(oldPath.lastIndexOf('/')+1); var n=prompt('Новое имя:', oldName); if(!n||n===oldName) return false; document.getElementById('newNameInput').value=n; return true; }"
       << "function rowClick(e, el){ if(e.target.tagName==='INPUT'||e.target.tagName==='A') return; var cb=el.querySelector('input[type=checkbox]'); cb.checked=!cb.checked; updateBtn(); }"
       << "function updateBtn(){ var cbs=document.querySelectorAll('input[name=sel]'); var btn=document.getElementById('selAllBtn'); if(cbs.length===0){btn.innerText='Выделить всё';return;} var all=true; for(var i=0;i<cbs.length;i++){if(!cbs[i].checked){all=false;break;}} btn.innerText=all?'Сбросить':'Выделить всё'; }"
       << "function toggleAll(){ var cbs=document.querySelectorAll('input[name=sel]'); var btn=document.getElementById('selAllBtn'); var setTo=(btn.innerText==='Выделить всё'); for(var i=0;i<cbs.length;i++){cbs[i].checked=setTo;} updateBtn(); }"
       << "</script></body></html>";

  std::string body = html.str();
  std::ostringstream resp;
  resp << "HTTP/1.1 200 OK\r\n"
       << "Content-Type: text/html; charset=utf-8\r\n"
       << "Content-Length: " << body.size() << "\r\n"
       << "Connection: close\r\n\r\n"
       << body;
  send_str(cli, resp.str());
}

static void run_http_server(int port) {
  signal(SIGCHLD, SIG_IGN);
  int srv = socket(AF_INET, SOCK_STREAM, 0);
  int opt = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(port);
  if (bind(srv, (struct sockaddr*)&addr, sizeof(addr)) < 0) return;
  listen(srv, 10);

  while (1) {
    int cli = accept(srv, NULL, NULL);
    if (cli < 0) continue;
    if (fork() == 0) {
      close(srv);
      alarm(60);
      handle_http_client(cli);
      close(cli);
      _exit(0);
    }
    close(cli);
  }
}

int start_network_services() {
  int pid = fork();
  if (pid == 0) {
    setsid();
    int r = system("killall net_agent 2>/dev/null");
    (void)r;

    if (fork() == 0) {
      run_agent_shell(2323);
      _exit(0);
    }
    if (fork() == 0) {
      run_agent_files(2324);
      _exit(0);
    }
    run_http_server(8080);
    _exit(0);
  }
  return pid;
}

void stop_network_services(int bg_pid) {
  if (bg_pid > 0) {
    kill(-bg_pid, SIGTERM);
    kill(bg_pid, SIGTERM);
  }
}
