// linux-sky.cpp — Ubuntu için şeffaf, tıklama geçirgen masaüstü gökyüzü widget'ı
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>
#include <string>
#include <limits.h>
#include <unistd.h>

int main(int argc, char** argv) {
  gtk_init(&argc, &argv);

  GtkWidget* win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(win), "Share Sky");
  gtk_window_set_default_size(GTK_WINDOW(win), 320, 260);
  gtk_window_set_decorated(GTK_WINDOW(win), FALSE);
  gtk_window_set_skip_taskbar_hint(GTK_WINDOW(win), TRUE);
  gtk_window_set_skip_pager_hint(GTK_WINDOW(win), TRUE);
  gtk_window_set_keep_below(GTK_WINDOW(win), TRUE);
  gtk_widget_set_app_paintable(win, TRUE);

  GdkScreen* screen = gtk_widget_get_screen(win);
  GdkVisual* visual = gdk_screen_get_rgba_visual(screen);
  if (visual) gtk_widget_set_visual(win, visual);

  WebKitWebView* web = WEBKIT_WEB_VIEW(webkit_web_view_new());
  GdkRGBA trans = {0, 0, 0, 0};
  webkit_web_view_set_background_color(web, &trans);
  gtk_container_add(GTK_CONTAINER(win), GTK_WIDGET(web));

  // Çalıştırıldığı klasördeki sky.html yolunu bul
  char buf[PATH_MAX];
  ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  std::string dir(len > 0 ? std::string(buf, len) : ".");
  dir = dir.substr(0, dir.find_last_of('/'));
  std::string url = "file://" + dir + "/sky.html";
  webkit_web_view_load_uri(web, url.c_str());

  // Sağ üst köşeye konumlandır
  GdkRectangle work;
  gdk_monitor_get_workarea(gdk_display_get_primary_monitor(gdk_display_get_default()), &work);
  gtk_window_move(GTK_WINDOW(win), work.x + work.width - 344, work.y + 24);

  g_signal_connect(win, "destroy", G_CALLBACK(gtk_main_quit), nullptr);
  gtk_widget_show_all(win);
  gtk_main();
  return 0;
}