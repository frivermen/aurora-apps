#ifndef WIFI_HTTPD_H
#define WIFI_HTTPD_H

// Запускает фоновые демоны:
// - HTTP файловый менеджер (/media/) на порту 8080
// - net_agent на портах 2323 (shell) и 2324 (file push)
// Возвращает PID главного фонового процесса для остановки при выходе
int start_network_services();
void stop_network_services(int bg_pid);

#endif
