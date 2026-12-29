/* winboot-gui — winboot 的 GTK3 图形界面（单窗口 + 自动识别系统）
 * 编译: gcc winboot-gui.c -o winboot-gui $(pkg-config --cflags --libs gtk+-3.0)
 */
#include <gtk/gtk.h>
#include <string.h>
#include <stdlib.h>
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#include <ctype.h>

#define WINBOOT "/usr/local/bin/winboot"
#define MAX_FAMS 16

static GtkWidget *g_win, *g_status, *g_askbox, *g_qtitle, *g_qsub, *g_chipbar, *g_btns;
static GtkTextBuffer *g_buf;
static GtkWidget *g_chips[MAX_FAMS];
static int g_nchips = 0;

typedef struct { char key[48]; char name[64]; char id[8]; } Fam;
static GArray *g_fams;
static int g_cur = -1;      /* 当前系统所在 family 下标 */
static int g_target_idx = -1;

static const char *CSS =
    ".hdr-title { font-weight: 700; font-size: 14px; }"
    ".q-title { font-weight: 700; font-size: 13px; }"
    ".askbox { border: 1px solid alpha(currentColor, 0.18);"
    "          border-radius: 8px; padding: 12px; }"
    "button { border-radius: 6px; padding: 6px 14px; }"
    ".chipbar { border-radius: 999px; padding: 4px;"
    "           background: alpha(currentColor, 0.07); }"
    ".chip { border-radius: 999px; padding: 6px 14px; border: none;"
    "        background: transparent; color: alpha(currentColor, 0.75);"
    "        box-shadow: none; }"
    ".chip:checked { background: #3d7cc9; color: #ffffff; }";

/* 执行命令，返回 stdout+stderr 合并文本 */
static char *run_cmd(const char *cmd, gint *rc_out) {
    char *out = NULL, *err = NULL;
    gint st = 0;
    GError *e = NULL;
    gboolean ok = g_spawn_command_line_sync(cmd, &out, &err, &st, &e);
    if (!ok) {
        g_free(out);
        out = e ? g_strdup(e->message) : g_strdup("(命令启动失败)");
        if (e) g_error_free(e);
        if (rc_out) *rc_out = -1;
        g_free(err);
        return out;
    }
    if (err && *err) {
        char *merged = g_strconcat(out, "\n", err, NULL);
        g_free(out);
        out = merged;
    }
    g_free(err);
    if (rc_out) *rc_out = st;
    return out ? out : g_strdup("");
}

static void log_out(const char *tag, const char *out) {
    gtk_text_buffer_insert_at_cursor(g_buf, tag, -1);
    gtk_text_buffer_insert_at_cursor(g_buf, out, -1);
    gtk_text_buffer_insert_at_cursor(g_buf, "\n\n", 2);
}

/* 取某行行内 "Key:" 后的值（去空白）；找不到返回 NULL */
static char *field_of(const char *out, const char *key) {
    size_t klen = strlen(key);
    for (const char *p = out; *p; ) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= klen && strncmp(p, key, klen) == 0) {
            const char *v = p + klen;
            while (*v == ' ' || *v == '\t') v++;
            size_t vlen = strcspn(v, " \t\r\n");
            if (vlen == 0) return NULL;
            return g_strndup(v, vlen);
        }
        if (!nl) break;
        p = nl + 1;
    }
    return NULL;
}

/* 取 Boot<id>* 行的标签（制表符前部分） */
static char *label_for(const char *out, const char *id) {
    char prefix[16];
    g_snprintf(prefix, sizeof prefix, "Boot%s*", id);
    size_t plen = strlen(prefix);
    for (const char *p = out; *p; ) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= plen && strncmp(p, prefix, plen) == 0) {
            const char *tab = memchr(p, '\t', len);
            size_t lend = tab ? (size_t)(tab - p) : len;
            return g_strndup(p + plen, lend - plen);
        }
        if (!nl) break;
        p = nl + 1;
    }
    return NULL;
}

/* 标签归类：windows / linux / macos / android / ios / 原标签 */
static char *classify(const char *label, char *key_out, size_t ksz) {
    char *l = g_ascii_strdown(label, -1);
    const char *key;
    if (strstr(l, "windows")) key = "windows";
    else if (strstr(l, "debian") || strstr(l, "ubuntu") || strstr(l, "fedora") ||
             strstr(l, "arch") || strstr(l, "centos") || strstr(l, "rhel") ||
             strstr(l, "suse") || strstr(l, "mint") || strstr(l, "gentoo") ||
             strstr(l, "manjaro") || strstr(l, "alpine") || strstr(l, "rocky") ||
             strstr(l, "alma") || strstr(l, "linux")) key = "linux";
    else if (strstr(l, "mac")) key = "macos";
    else if (strstr(l, "android")) key = "android";
    else if (strstr(l, "ios") || strstr(l, "iphone") || strstr(l, "ipad")) key = "ios";
    else key = l;
    g_strlcpy(key_out, key, ksz);
    g_free(l);
    /* 显示名 */
    if (!strcmp(key, "windows")) return g_strdup("Windows");
    if (!strcmp(key, "linux")) return g_strdup("Linux");
    if (!strcmp(key, "macos")) return g_strdup("macOS");
    if (!strcmp(key, "android")) return g_strdup("Android");
    if (!strcmp(key, "ios")) return g_strdup("iOS");
    return g_strdup(label);
}

/* 识别系统：按 BootOrder 顺序归类去重，返回 family 数组 */
static void detect(void) {
    gint rc = 0;
    char *out = run_cmd("efibootmgr", &rc);
    g_fams = g_array_new(FALSE, FALSE, sizeof(Fam));
    g_cur = -1;
    char *order = field_of(out, "BootOrder:");
    char *cur = field_of(out, "BootCurrent:");
    if (order) {
        char *save = NULL;
        for (char *tok = strtok_r(order, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
            if (strlen(tok) < 4) continue;
            char *id = g_strndup(tok, 4);
            char *label = label_for(out, id);
            if (!label) { g_free(id); continue; }
            char key[48];
            char *name = classify(label, key, sizeof key);
            g_free(label);
            gboolean seen = FALSE;
            for (guint i = 0; i < g_fams->len; i++) {
                Fam *f = &g_array_index(g_fams, Fam, i);
                if (!strcmp(f->key, key)) { seen = TRUE; break; }
            }
            if (!seen && g_fams->len < MAX_FAMS) {
                Fam f = {0};
                g_strlcpy(f.key, key, sizeof f.key);
                g_strlcpy(f.name, name, sizeof f.name);
                g_strlcpy(f.id, id, sizeof f.id);
                g_array_append_val(g_fams, f);
            }
            g_free(name);
            g_free(id);
        }
    }
    if (cur) {
        for (guint i = 0; i < g_fams->len; i++) {
            Fam *f = &g_array_index(g_fams, Fam, i);
            if (!strcmp(f->id, cur)) { g_cur = (int)i; break; }
        }
    }
    g_free(order);
    g_free(cur);
    g_free(out);
}

static void refresh(void) {
    gint rc = 0;
    char *out = run_cmd("efibootmgr", &rc);
    gtk_text_buffer_set_text(g_buf, out, -1);
    char *id = field_of(out, "BootNext:");
    if (id) {
        char *label = label_for(out, id);
        char *msg = g_strdup_printf("当前一次性目标: Boot%s (%s)，重启一次后自动恢复原顺序", id, label ? label : "?");
        gtk_label_set_text(GTK_LABEL(g_status), msg);
        g_free(msg);
        g_free(label);
    } else {
        gtk_label_set_text(GTK_LABEL(g_status), "未设置一次性目标，启动顺序保持原样");
    }
    g_free(id);
    g_free(out);
}

static GtkWidget *g_vbox;
static GtkWidget *g_copy_btn;

/* 布局稳定后把窗口高度贴到内容 vbox 的自然高度，宽度保持不变 */
static gboolean settle_resize_cb(gpointer w) {
    GtkRequisition min, nat;
    gtk_widget_get_preferred_size(g_vbox, &min, &nat);
    gint cw = 0, ch = 0;
    gtk_window_get_size(GTK_WINDOW(w), &cw, &ch);
    if (getenv("WINBOOT_DEBUG")) {
        GList *chd = gtk_container_get_children(GTK_CONTAINER(g_vbox));
        for (GList *l = chd; l; l = l->next) {
            GtkRequisition a, b;
            gtk_widget_get_preferred_size(GTK_WIDGET(l->data), &a, &b);
            g_printerr("dbg child nat=%dx%d vis=%d\n", b.width, b.height,
                       gtk_widget_get_visible(GTK_WIDGET(l->data)));
        }
        g_list_free(chd);
        g_printerr("dbg vbox nat_h=%d cur_h=%d\n", nat.height, ch);
    }
    if (nat.height > 0 && (nat.height != ch))
        gtk_window_resize(GTK_WINDOW(w), cw > 0 ? cw : nat.width, nat.height);
    return G_SOURCE_REMOVE;
}

static void on_expander_toggled(GObject *exp, GParamSpec *ps, gpointer d) {
    (void)ps; (void)d;
    gtk_widget_set_visible(g_copy_btn, gtk_expander_get_expanded(GTK_EXPANDER(exp)));
    gtk_widget_queue_resize(g_win);
    /* 等重排完成再量高度，避免用到收起前的旧尺寸 */
    g_timeout_add(250, settle_resize_cb, g_win);
}

static gboolean restore_label_cb(gpointer b) {
    gtk_button_set_label(GTK_BUTTON(b), "复制");
    return G_SOURCE_REMOVE;
}

static void on_copy(GtkButton *b, gpointer d) {
    (void)d;
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(g_buf, &s, &e);
    char *text = gtk_text_buffer_get_text(g_buf, &s, &e, FALSE);
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text, -1);
    g_free(text);
    gtk_button_set_label(GTK_BUTTON(b), "已复制");
    g_timeout_add(1500, restore_label_cb, b);
}

static gboolean g_syncing = FALSE;

static void on_chip(GtkToggleButton *b, gpointer idx_p) {
    if (g_syncing) return;
    int idx = GPOINTER_TO_INT(idx_p);
    if (b && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(b))) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b), TRUE);
        return;
    }
    g_target_idx = idx;
    g_syncing = TRUE;
    for (int i = 0; i < g_nchips; i++)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_chips[i]), i == idx);
    g_syncing = FALSE;
}

/* 按钮数据: "--now" = 设置并重启；NULL = 取消 */
static void on_answer(GtkButton *b, gpointer arg) {
    (void)b;
    gtk_widget_hide(g_askbox);
    const char *now = (const char *)arg;
    if (!now || g_target_idx < 0) {
        refresh();
        return;
    }
    Fam *f = &g_array_index(g_fams, Fam, g_target_idx);
    char cmd[256];
    g_snprintf(cmd, sizeof cmd, "sudo -n %s --bootnext %s", WINBOOT, f->id);
    gint rc = 0;
    char *out = run_cmd(cmd, &rc);
    log_out(rc == 0 ? "[设置成功]" : "[设置失败]", out);
    g_free(out);
    if (rc == 0 && !strcmp(now, "--now")) {
        out = run_cmd("sudo -n " WINBOOT " --reboot", &rc);
        log_out(rc == 0 ? "[重启中]" : "[重启失败，可手动 reboot]", out);
        g_free(out);
    }
    refresh();
}

/* 每个桌面会话只允许一个实例：按会话显示名加 flock，
 * 前端会话与 noVNC 等后台会话键不同、互不冲突，总数不限 */
static gboolean acquire_session_lock(void) {
    const char *sess = g_getenv("WAYLAND_DISPLAY");
    if (!sess || !*sess) sess = g_getenv("DISPLAY");
    if (!sess || !*sess) sess = g_getenv("XDG_SESSION_ID");
    if (!sess || !*sess) sess = "default";
    char skey[128];
    size_t j = 0;
    for (size_t i = 0; sess[i] && j < sizeof skey - 1; i++)
        skey[j++] = isalnum((unsigned char)sess[i]) ? sess[i] : '_';
    skey[j] = '\0';
    char lock_path[192];
    g_snprintf(lock_path, sizeof lock_path, "/tmp/winboot-gui-%s.lock", skey);
    int fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (fd < 0)
        fd = open("/tmp/winboot-gui.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (fd < 0)
        return TRUE;  /* 锁文件建不了就不限制，保证可用 */
    if (flock(fd, LOCK_EX | LOCK_NB) != 0)
        return FALSE; /* 本会话已有实例在前端 */
    char pidbuf[32];
    g_snprintf(pidbuf, sizeof pidbuf, "%d\n", (int)getpid());
    ssize_t w = write(fd, pidbuf, strlen(pidbuf));
    (void)w;
    return TRUE;      /* fd 不关闭，进程退出自动释放 */
}

int main(int argc, char **argv) {
    if (!acquire_session_lock())
        return 0;     /* 静默退出：该桌面会话已有一个实例 */

    gtk_init(&argc, &argv);

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                              GTK_STYLE_PROVIDER(css),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    g_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(g_win), "winboot — 一次性启动切换");
    gtk_widget_set_size_request(g_win, 560, -1);  /* 宽度下限 560，高度跟内容走 */
    gtk_window_set_icon_name(GTK_WINDOW(g_win), "winboot");
    g_signal_connect(g_win, "destroy", G_CALLBACK(gtk_main_quit), NULL);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    g_vbox = vbox;
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 16);
    gtk_container_add(GTK_CONTAINER(g_win), vbox);

    /* 标题行 */
    GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *ico = gtk_image_new_from_icon_name("winboot", GTK_ICON_SIZE_LARGE_TOOLBAR);
    GtkWidget *title = gtk_label_new("winboot — 一次性启动切换");
    gtk_style_context_add_class(gtk_widget_get_style_context(title), "hdr-title");
    gtk_box_pack_start(GTK_BOX(hdr), ico, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hdr), title, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hdr, FALSE, FALSE, 0);

    g_status = gtk_label_new("读取启动项…");
    gtk_label_set_line_wrap(GTK_LABEL(g_status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(g_status), 0.0);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_status), "dim-label");
    gtk_box_pack_start(GTK_BOX(vbox), g_status, FALSE, FALSE, 0);

    /* 询问/说明区 */
    g_askbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_askbox), "askbox");
    g_qtitle = gtk_label_new("");
    gtk_style_context_add_class(gtk_widget_get_style_context(g_qtitle), "q-title");
    gtk_label_set_xalign(GTK_LABEL(g_qtitle), 0.0);
    g_qsub = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(g_qsub), TRUE);
    gtk_label_set_xalign(GTK_LABEL(g_qsub), 0.0);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_qsub), "dim-label");
    g_chipbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_chipbar), "chipbar");
    g_btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *b_now = gtk_button_new_with_label("设置并重启");
    gtk_style_context_add_class(gtk_widget_get_style_context(b_now), "suggested-action");
    g_signal_connect(b_now, "clicked", G_CALLBACK(on_answer), (gpointer)"--now");
    GtkWidget *b_no = gtk_button_new_with_label("取消");
    g_signal_connect(b_no, "clicked", G_CALLBACK(on_answer), (gpointer)NULL);
    gtk_box_pack_start(GTK_BOX(g_btns), b_now, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(g_btns), b_no, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(g_askbox), g_qtitle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(g_askbox), g_qsub, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(g_askbox), g_chipbar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(g_askbox), g_btns, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), g_askbox, FALSE, FALSE, 0);

    /* 启动项列表：可展开/收起；复制按钮在标题行右侧，收起时隐藏 */
    GtkWidget *expander = gtk_expander_new(NULL);
    GtkWidget *xlab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(xlab), gtk_label_new("启动项"), FALSE, FALSE, 0);
    g_copy_btn = gtk_button_new_with_label("复制");
    g_signal_connect(g_copy_btn, "clicked", G_CALLBACK(on_copy), NULL);
    gtk_box_pack_end(GTK_BOX(xlab), g_copy_btn, FALSE, FALSE, 0);
    gtk_widget_set_visible(g_copy_btn, FALSE);
    gtk_expander_set_label_widget(GTK_EXPANDER(expander), xlab);
    g_signal_connect(expander, "notify::expanded", G_CALLBACK(on_expander_toggled), NULL);
    gtk_box_pack_start(GTK_BOX(vbox), expander, TRUE, TRUE, 0);

    GtkWidget *elist = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(scroll, -1, 150);  /* 展开态列表固定约 8 行，多的滚动 */
    g_buf = gtk_text_buffer_new(NULL);
    GtkWidget *view = gtk_text_view_new_with_buffer(g_buf);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(elist), scroll, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(expander), elist);

    gtk_widget_show_all(g_win);
    gtk_expander_set_expanded(GTK_EXPANDER(expander), FALSE);  /* 默认收起 */
    /* show_all 会把隐藏按钮重新显示；按实际展开态同步一次复制按钮可见性 */
    gtk_widget_set_visible(g_copy_btn, gtk_expander_get_expanded(GTK_EXPANDER(expander)));
    if (getenv("WINBOOT_EXPAND"))
        gtk_expander_set_expanded(GTK_EXPANDER(expander), TRUE);
    g_timeout_add(300, settle_resize_cb, g_win);

    detect();
    guint n = g_fams ? g_fams->len : 0;

    if (n <= 1) {
        /* 单系统：只说明 */
        const char *name = n == 1 ? g_array_index(g_fams, Fam, 0).name : "未知";
        char *msg = g_strdup_printf("只识别到一个系统：%s（即当前系统），非多系统环境，无需一次性切换。", name);
        gtk_label_set_text(GTK_LABEL(g_qtitle), "单系统环境");
        gtk_label_set_text(GTK_LABEL(g_qsub), msg);
        g_free(msg);
        gtk_widget_hide(g_chipbar);
        gtk_widget_hide(g_btns);
    } else {
        if (n == 2) {
            /* 双系统：不显示选择器，目标 = 非当前系统 */
            g_target_idx = (g_cur == 0) ? 1 : (g_cur == 1 ? 0 : 0);
            Fam *f = &g_array_index(g_fams, Fam, g_target_idx);
            char *msg = g_strdup_printf("是否一次性启动到 %s？", f->name);
            gtk_label_set_text(GTK_LABEL(g_qtitle), msg);
            g_free(msg);
            gtk_label_set_text(GTK_LABEL(g_qsub),
                "同意后将设置一次性启动并立即重启；BootNext 只生效一次，之后自动回到原系统。");
            gtk_widget_hide(g_chipbar);
        } else {
            /* 多系统：芯片选择器 */
            gtk_label_set_text(GTK_LABEL(g_qtitle), "识别到多个系统，请选择目标：");
            gtk_label_set_text(GTK_LABEL(g_qsub),
                "同意后将设置一次性启动到所选系统并立即重启。");
            gtk_widget_show(g_chipbar);
            for (guint i = 0; i < n && (int)i < MAX_FAMS; i++) {
                Fam *f = &g_array_index(g_fams, Fam, i);
                GtkWidget *chip = gtk_toggle_button_new_with_label(f->name);
                gtk_style_context_add_class(gtk_widget_get_style_context(chip), "chip");
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chip), (int)i == (g_cur < 0 ? 0 : -2));
                g_signal_connect(chip, "toggled", G_CALLBACK(on_chip), GINT_TO_POINTER((int)i));
                g_chips[g_nchips++] = chip;
                gtk_box_pack_start(GTK_BOX(g_chipbar), chip, FALSE, FALSE, 0);
            }
            g_target_idx = (g_cur >= 0 && (guint)g_cur < n) ? (g_cur == 0 ? 1 : 0) : 0;
            on_chip(NULL, GINT_TO_POINTER(g_target_idx));
        }
        gtk_widget_show(g_btns);
    }

    /* 免密 sudo 检查 */
    gint rc = 0;
    char *sudo_list = run_cmd("sudo -n -l", &rc);
    if (rc != 0 || !strstr(sudo_list, WINBOOT)) {
        gtk_label_set_text(GTK_LABEL(g_status),
                           "警告: 免密 sudo 未配置，设置会失败 (见 /etc/sudoers.d/winboot)");
        gtk_widget_set_sensitive(g_btns, FALSE);
    }
    g_free(sudo_list);

    refresh();
    gtk_main();
    return 0;
}