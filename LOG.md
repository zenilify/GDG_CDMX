# Bitácora de construcción — 9 dic 2026 (hora CDMX)

| Hora | Qué |
|---|---|
| 12:50 | Idea del equipo: guía de evento para organizadores y visitantes, en una Tab5. Problemas observados en el DevFest (ver SPEC §0). |
| 13:00 | Fotos del letrero "Campus Map" y del plan de evacuación N1 → esquema de edificios para el mapa. |
| 13:10 | Lectura del firmware PAPP OS (ESP-IDF 6.0.3, LVGL 9) para agregar una app sin romper las demás: patrón de `line.c`, `app_frame()`, tiles del Home. |
| 13:20 | `data/event.json`: 5 salas, 20 charlas (agenda pública de la Carpa General + talleres + hackathon), FAQ, checklist, staff. |
| 13:22 | `firmware/main/event.c` (~330 líneas): 6 pantallas, banner, mapa esquemático, descarga cada 60 s desde GitHub raw (TLS con el bundle de certificados, sin token). |
| 13:24 | Integración: tile "Evento" en el Home (tecla `v`), `EMBED_TXTFILES assets/event.json`, `event_leave()` al volver al Home. Copia aparte del firmware para no tocar el original. |
| 13:25 | Build en el servidor de build (Docker, imagen ESP-IDF fijada): **exit 0 a la primera**. |
| 13:27 | Flash por USB desde la MacBook, solo la app en 0x10000: 6.4 MB en 26.6 s, hash verificado. |
| 13:28 | Prueba en el dispositivo por consola serie: `key v` abre Evento; captura de pantalla (`docs/img/tab5-ahora.jpg`). Ahora/Siguiente correctos para la hora. Sin Wi-Fi en ese momento → usó la copia integrada (caso borde cubierto). |
| 13:35 | SPEC-001, esta bitácora y la presentación (`docs/pitch.html`) subidas al repo. |

## Pendiente / siguiente

- Confirmar en sitio dónde están la Carpa, Sala 1, Sala 2 y la arena (hoy dicen "confirmar") y corregir `data/event.json`.
- Probar la actualización en vivo con el Tab5 en un hotspot.
- Siguientes pasos: modo staff con PIN, estado de sala con un botón físico por puerta, preguntas por voz (Gemini), QR para abrir la misma guía en el teléfono.
