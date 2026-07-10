with open('user/browser.c', 'r') as f: lines = f.readlines()
start = -1
for i, l in enumerate(lines):
    if 'static void fetch_url(' in l: start = i; break

if start != -1:
    end = -1
    for i in range(start, len(lines)):
        if '/* ── Full page repaint' in lines[i]: end = i; break
    
    if end != -1:
        new_lines = lines[:start]
        new_lines.append('''static void fetch_url(const char *url) {
    char host[64];
    char path[128];
    const char *p = url;
    if (p[0]=='h' && p[1]=='t' && p[2]=='t' && p[3]=='p' && p[4]==':' && p[5]=='/' && p[6]=='/') p += 7;
    int hl = 0;
    while (*p && *p != '/' && hl < 63) host[hl++] = *p++;
    host[hl] = '\\0';
    int pl = 0;
    if (*p == '/') {
        while (*p && pl < 127) path[pl++] = *p++;
    } else {
        path[0] = '/'; pl = 1;
    }
    path[pl] = '\\0';

    uint32_t ip = gethostbyname(host);
    if (!ip) {
        g_raw_len = 0; find_body(); return;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { g_raw_len = 0; find_body(); return; }

    sockaddr_in_t addr;
    addr.sin_family = AF_INET;
    addr.sin_port = 80;
    addr.sin_addr = ip;

    if (connect(fd, &addr, sizeof(addr)) < 0) {
        g_raw_len = 0; find_body(); return;
    }

    char req[256];
    int reql = 0;
    const char *req1 = "GET ";
    while (*req1) req[reql++] = *req1++;
    for (int i=0; path[i]; i++) req[reql++] = path[i];
    const char *req2 = " HTTP/1.0\\r\\nHost: ";
    while (*req2) req[reql++] = *req2++;
    for (int i=0; host[i]; i++) req[reql++] = host[i];
    const char *req3 = "\\r\\nConnection: close\\r\\n\\r\\n";
    while (*req3) req[reql++] = *req3++;
    
    send(fd, req, reql, 0);

    g_raw_len = 0;
    int n;
    while ((n = recv(fd, g_raw + g_raw_len, RAW_MAX - 1 - g_raw_len, 0)) > 0) {
        g_raw_len += n;
    }
    g_raw[g_raw_len] = '\\0';

    find_body();
}

static void submit_url(void) {
    g_scroll = 0;
    fill(0, CHROME_H, g_W, g_H - CHROME_H, C_BG);
    px_str(g_px, g_W, g_H, MARGIN, CHROME_H + 20, "Loading...", 1, C_NOMSG);
    wm_present(g_win);
    
    fetch_url(g_url);
    
    draw_chrome(g_url);
    repaint(g_body, g_body_len);
    wm_present(g_win);
}

''')
        new_lines.extend(lines[end:])
        with open('user/browser.c', 'w') as f:
            f.writelines(new_lines)
        print('Fixed.')
    else: print('end not found')
else: print('start not found')
