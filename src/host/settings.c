/* Opciones del port: un INI sencillo, "clave = valor", con # para comentarios. */
#include "settings.h"

#include "psprecomp/window.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

divaex_settings g_settings = { 0, 2, 0, 1, 0, 100, 1, 0, 1, 0, 0, 0, 0, 1 };

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void settings_save(const char *data_dir) {
    static const char *const WIN[] = { "ventana", "sin_bordes", "completa" };
    char path[1100];
    snprintf(path, sizeof path, "%s/settings.ini", data_dir);
    FILE *f = fopen(path, "w");
    if (!f) { fprintf(stderr, "[ajustes] no se pudo escribir %s\n", path); return; }
    fprintf(f,
        "# DivaExtendRecomp: opciones (las usa el juego al arrancar; el launcher las edita).\n"
        "\n"
        "# Renderizador: gl (OpenGL 3.3, recomendado) o software (sin GPU, más lento).\n"
        "renderizador = %s\n"
        "# Resolución interna, de 1 a 8 veces la de la PSP (480x272). 1 para equipos modestos.\n"
        "escala = %d\n"
        "# Ventana: ventana, sin_bordes o completa. F11 o Alt+Enter cambian durante el juego.\n"
        "ventana = %s\n"
        "# Suavizar la imagen al escalarla: 1 sí, 0 no (píxeles nítidos).\n"
        "suavizado = %d\n"
        "# Mostrar el contador de FPS: 1 sí, 0 no.\n"
        "mostrar_fps = %d\n"
        "# Volumen general, de 0 a 100.\n"
        "volumen = %d\n"
        "# Sincronizar con el monitor (VSync): 1 sí (sin cortes en la imagen), 0 no.\n"
        "vsync = %d\n"
        "# 60 FPS en vez de 30 (experimental; casi duplica el trabajo de la gráfica): 1 sí, 0 no.\n"
        "60fps = %d\n"
        "# Saltar el dibujo de un fotograma cuando el anterior no llegó a tiempo (el juego\n"
        "# sigue avanzando a su ritmo, con menos imágenes): 1 sí, 0 no.\n"
        "frameskip = %d\n"
        "# Aspecto: mantener (bandas), estirar (llenar la pantalla) o recortar (llenar sin deformar).\n"
        "aspecto = %s\n"
        "# Idioma: vacío para el japonés original, o el nombre de una traducción instalada (game\\lang).\n"
        "idioma = %s\n"
        "\n"
        "# Mando: qué botón físico hace cada botón de PSP. Nombres: a, b, x, y,\n"
        "# lb, rb, lt, rt, start, back, lstick, rstick, arriba, abajo, izquierda, derecha.\n"
        "# Se pueden poner varios separados por '+' (por ejemplo, lb + lt).\n"
        "mando_arriba = arriba\n"
        "mando_abajo = abajo\n"
        "mando_izquierda = izquierda\n"
        "mando_derecha = derecha\n"
        "mando_cruz = a\n"
        "mando_circulo = b\n"
        "mando_cuadrado = x\n"
        "mando_triangulo = y\n"
        "mando_l = lb + lt\n"
        "mando_r = rb + rt\n"
        "mando_start = start\n"
        "mando_select = back\n"
        "\n"
        "# La palanca izquierda, ¿pulsa también la cruz? 0 no (recomendado): en la\n"
        "# vista de personaje la palanca gira y acerca, y con la cruz a la vez cada\n"
        "# movimiento entra dos veces. 1 sí (para navegar los menús con la palanca).\n"
        "palanca_cruz = 0\n"
        "# Zoom de la vista de personaje/PV: palanca (como el juego) o botones.\n"
        "# Con botones, la palanca vertical deja de hacer zoom y lo hacen éstos.\n"
        "zoom = palanca\n"
        "zoom_mas = rt\n"
        "zoom_menos = lt\n",
        g_settings.nullr ? "null" : g_settings.software ? "software" : "gl", g_settings.scale, WIN[clampi(g_settings.window_mode, 0, 2)],
        g_settings.smooth, g_settings.show_fps, g_settings.volume, g_settings.vsync, g_settings.fps60,
        (const char *[]){ "mantener", "estirar", "recortar" }[clampi(g_settings.aspect, 0, 2)], g_settings.lang,
        g_settings.stick_dpad ? 1 : 0, g_settings.zoom_buttons ? "botones" : "palanca");
    fclose(f);
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static void apply(const char *key, const char *val) {
    if (!strcmp(key, "renderizador")) {
        g_settings.software = !strcmp(val, "software");
        g_settings.nullr = !strcmp(val, "null");
    }
    else if (!strcmp(key, "escala")) g_settings.scale = clampi(atoi(val), 1, 8);
    else if (!strcmp(key, "ventana"))
        g_settings.window_mode = !strcmp(val, "completa") ? 2 : !strcmp(val, "sin_bordes") ? 1 : 0;
    else if (!strcmp(key, "suavizado")) g_settings.smooth = atoi(val) != 0;
    else if (!strcmp(key, "mostrar_fps")) g_settings.show_fps = atoi(val) != 0;
    else if (!strcmp(key, "volumen")) g_settings.volume = clampi(atoi(val), 0, 100);
    else if (!strcmp(key, "vsync")) g_settings.vsync = atoi(val) != 0;
    else if (!strcmp(key, "60fps")) g_settings.fps60 = atoi(val) != 0;
    else if (!strcmp(key, "frameskip")) g_settings.frameskip = atoi(val) != 0;
    else if (!strcmp(key, "aspecto"))
        g_settings.aspect = !strcmp(val, "estirar") ? 1 : !strcmp(val, "recortar") ? 2 : 0;
    else if (!strcmp(key, "idioma")) snprintf(g_settings.lang, sizeof g_settings.lang, "%s", val);
    else if (!strcmp(key, "palanca_cruz")) g_settings.stick_dpad = atoi(val) != 0;
    else if (!strcmp(key, "zoom")) g_settings.zoom_buttons = !strcmp(val, "botones");
    else if (!strcmp(key, "zoom_mas") || !strcmp(key, "zoom_menos")) {
        const uint32_t m = psp_window_pad_mask(val);
        if (m) {
            if (key[5] == 'm') g_settings.zoom_up = m; else g_settings.zoom_down = m;
        } else fprintf(stderr, "[ajustes] %s: no reconozco «%s»\n", key, val);
    }
    else if (!strncmp(key, "mando_", 6)) {
        /* mando_<botón de PSP> = <botones del mando separados por '+'>, p. ej.
         * mando_l = lb + lt. En el orden de PSP_BIND_*. */
        static const char *const NAME[DIVAEX_PAD_BINDS] = {
            "arriba", "derecha", "abajo", "izquierda", "cruz", "circulo",
            "cuadrado", "triangulo", "l", "r", "start", "select",
        };
        for (int i = 0; i < DIVAEX_PAD_BINDS; i++) {
            if (strcmp(key + 6, NAME[i])) continue;
            const uint32_t m = psp_window_pad_mask(val);
            if (m) g_settings.pad[i] = m;
            else fprintf(stderr, "[ajustes] %s: no reconozco «%s»\n", key, val);
            return;
        }
        fprintf(stderr, "[ajustes] clave desconocida: %s\n", key);
    }
    else fprintf(stderr, "[ajustes] clave desconocida: %s\n", key);
}

void settings_load(const char *data_dir) {
    char path[1100];
    snprintf(path, sizeof path, "%s/settings.ini", data_dir);
    FILE *f = fopen(path, "r");
    if (!f) {
        settings_save(data_dir);
        fprintf(stderr, "[ajustes] creado %s con los valores por defecto\n", path);
        return;
    }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == '#' || *s == ';') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        apply(trim(s), trim(eq + 1));
    }
    fclose(f);
    fprintf(stderr, "[ajustes] %s: renderizador %s, escala %d, ventana %d, aspecto %d, suavizado %d, fps %d, volumen %d, vsync %d, 60fps %d, frameskip %d, palanca_cruz %d, zoom %s\n",
            path, g_settings.nullr ? "null" : g_settings.software ? "software" : "gl", g_settings.scale, g_settings.window_mode,
            g_settings.aspect, g_settings.smooth, g_settings.show_fps, g_settings.volume, g_settings.vsync,
            g_settings.fps60, g_settings.frameskip, g_settings.stick_dpad ? 1 : 0, g_settings.zoom_buttons ? "botones" : "palanca");
}
