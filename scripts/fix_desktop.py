with open('kernel/wm/Desktop.cpp', 'r', encoding='utf-8') as f: lines = f.read().split('\n')

for i, line in enumerate(lines):
    if 'draw_taskmgr_content();' in line:
        insert_idx = i + 1
        break

lines_to_insert = [
    '    draw_notepad_content();',
    '',
    '    for (int i = 0; i < cnt; i++)',
    '        m_wins[order[i]]->draw(fb, fw, fh);',
    '',
    '    draw_taskbar(fb, fw, fh);',
    '    draw_launcher(fb, fw, fh);',
    '',
    '    /* ── Performance Stats (Top Right) ── */',
    '    static uint64_t last_tick = 0;',
    '    static int frames = 0;',
    '    static int fps = 0;',
    '    frames++;',
    '    uint64_t now = pit_ticks();',
    '    if (now - last_tick >= 100) {',
    '        fps = frames;',
    '        frames = 0;',
    '        last_tick = now;',
    '    }',
    '',
    '    char fps_str[32];',
    '    fps_str[0] = \'\\0\';',
    '    scat(fps_str, 32, "FPS: ");',
    '    char num[20];',
    '    u64_to_str(num, fps);',
    '    scat(fps_str, 32, num);',
    '',
    '    int text_len = 0;',
    '    for (int i = 0; fps_str[i]; i++) text_len += 8;',
    '    int box_w = text_len + 8;',
    '    int box_x = fw - box_w;',
    '',
    '    Window::fill(fb, fw, fh, box_x, 0, box_w, 16, 0xFF111111);',
    '    Window::draw_str(fb, fw, fh, box_x + 4, 4, fps_str, 1, 0xFFA6E3A1);',
    '}',
    '',
    '/* ── Taskbar ───────────────────────────────────────────────────────────────── */',
    '',
    'void Desktop::draw_taskbar(uint32_t *fb, int fw, int fh) {'
]

new_lines = lines[:insert_idx] + lines_to_insert + lines[insert_idx:]
with open('kernel/wm/Desktop.cpp', 'w', encoding='utf-8') as f: f.write('\n'.join(new_lines))
