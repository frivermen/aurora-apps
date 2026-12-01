#include "agent.h"

#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static pid_t pid_file_srv = -1;
static pid_t pid_shell_srv = -1;

static void run_file_server(int port) {
  signal(SIGCHLD, SIG_IGN);
  int srv = socket(AF_INET, SOCK_STREAM, 0);
  int opt = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(port);

  if (bind(srv, (struct sockaddr*)&addr, sizeof(addr)) < 0) _exit(1);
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
          std::vector<char> buf(8192);
          ssize_t n;
          while ((n = read(cli, &(*buf.begin()), buf.size())) > 0) {
            size_t wr = fwrite(&(*buf.begin()), 1, n, f);
            (void)wr;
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

static void run_shell_server(int port) {
  signal(SIGCHLD, SIG_IGN);
  int srv = socket(AF_INET, SOCK_STREAM, 0);
  int opt = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(port);

  if (bind(srv, (struct sockaddr*)&addr, sizeof(addr)) < 0) _exit(1);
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
      const char* banner = "=== Onyx Boox Aurora Root Shell ===\n";
      ssize_t wr = write(1, banner, strlen(banner));
      (void)wr;
      execl("/bin/sh", "sh", "-i", (char*)NULL);
      _exit(1);
    }
    close(cli);
  }
}

void start_embedded_agent() {
  int r = system("killall net_agent 2>/dev/null");
  (void)r;
  pid_file_srv = fork();
  if (pid_file_srv == 0) {
    run_file_server(2324);
  }
  pid_shell_srv = fork();
  if (pid_shell_srv == 0) {
    run_shell_server(2323);
  }
}

void stop_embedded_agent() {
  if (pid_file_srv > 0) {
    kill(pid_file_srv, SIGTERM);
    waitpid(pid_file_srv, NULL, 0);
    pid_file_srv = -1;
  }
  if (pid_shell_srv > 0) {
    kill(pid_shell_srv, SIGTERM);
    waitpid(pid_shell_srv, NULL, 0);
    pid_shell_srv = -1;
  }
}
