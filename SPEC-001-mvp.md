# SPEC-001 — OnStage: guía de evento en Tab5 (MVP)

**Equipo:** Los Devins · **Evento:** DevFest 2026 CDMX, hackathon (9 dic 2026) · **Estado:** MVP funcionando en el dispositivo

## 0. Problema (observado hoy)

- El registro con QR fue rápido, pero **organizadores y voluntarios no compartían la misma información**.
- El flujo no era claro: primero Registro (pulsera), después la fila de entrada, afuera y con frío. Personas formadas **sin registrarse** tuvieron que salir de la fila, y la apertura se retrasó.
- Las salas de taller (Sala 1, Sala 2) y la arena del hackathon se anunciaron muy rápido en el escenario. Nadie sabía a dónde ir y el staff tampoco.

**Hipótesis:** el problema no es el registro, es que el staff no tiene una sola fuente de verdad. Un archivo de datos y todas las pantallas al día.

## 1. Alcance

**Entra (MVP):**
- App **"Evento"** en una M5Stack Tab5 (ESP32-P4, pantalla 1280×720 táctil, LVGL 9), dentro del firmware PAPP OS.
- Seis pantallas: **Ahora** (qué pasa en cada sala ahora y qué sigue), **Mapa** (esquema del campus, toca una sala y se resalta su edificio, marcador "AQUÍ"), **Agenda**, **FAQ**, **Llegada** (checklist: QR → pulsera → fila), **Staff** (estado de cada sala: abierto / lleno / retraso, y quién atiende cada área).
- **Banner de avisos** arriba de todas las pantallas.
- **Una sola fuente de datos:** `data/event.json` en este repo. El Tab5 trae una copia integrada (funciona sin red) y la descarga de GitHub cada 60 s.

**Siguiente (reto Tangem, concepto):** tarjeta o anillo Tangem para pagar la comida y para identificarse en registro o a la entrada de un taller (la tarjeta firma un reto por NFC; requiere un lector NFC externo en la Tab5). No está en el MVP.

**Queda fuera (anti-sobreingeniería):** cuentas y login, escaneo de QR, conteo real de aforo con sensores, app móvil, panel web de administración, mapas interiores por piso, idiomas además del español.

## 2. Modelo de datos (`data/event.json`)

| Campo | Tipo | Uso |
|---|---|---|
| `event`, `venue`, `updated` | texto | encabezado y pie |
| `announcement` | texto | banner; vacío = sin banner |
| `here` | id de edificio | marcador "AQUÍ" en el mapa (dónde está este Tab5) |
| `rooms[]` | `{id, name, where, map, status}` | `map` = id de edificio del mapa; `status` = `open` \| `full` \| `delayed` |
| `talks[]` | `{start, end, room, title, speaker}` | horas `HH:MM` (CDMX); `room` = `rooms[].id` |
| `faq[]` | `{q, a}` | preguntas frecuentes |
| `checklist[]` | `{t}` | pasos de llegada |
| `staff[]` | `{area, who, contact}` | quién atiende dónde |

Ids de edificio del mapa: `aulas1`, `plaza`, `aulas2`, `cenote`, `biblio`, `cedetec`, `life`, `servicios`, `central`, `aulas3`, `acceso` (del letrero "Campus Map" del Tec CDMX).

**"Endpoint":** `GET https://raw.githubusercontent.com/zenilify/GDG_CDMX/main/data/event.json` (sin autenticación).

## 3. Casos borde

| Caso | Comportamiento |
|---|---|
| Sin Wi-Fi / GitHub no responde | Usa la copia integrada; el pie dice `datos: integrado` |
| JSON roto o sin `talks` | Se ignora la descarga, se queda el último bueno |
| Sin reloj (SNTP no sincronizó) | "Ahora" muestra lo siguiente de cada sala, sin "en curso" |
| Sala sin charlas | "Ahora: —", "Siguiente: —" |
| `announcement` vacío | Banner oculto |
| Sala con `map` desconocido | El botón existe pero no resalta nada |
| Caché de GitHub raw | Hasta ~5 min de retraso; para la demo se puede editar y reiniciar |

## 4. Criterios (build y verificación)

```bash
# en el host de build (Linux x86-64, Docker): ESP-IDF v6.0.3 fijado por digest
tools/build-local.sh            # -> build/papp_tab5.bin, exit 0
# flash solo la app (MacBook, Tab5 por USB-C)
python -m esptool --chip esp32p4 -p /dev/cu.usbmodemXXXX -b 921600 write-flash 0x10000 papp_tab5.bin
```

Verificación E2E en el dispositivo:
1. Home → tile **Evento** (o tecla `v`) abre la guía.
2. **Ahora** muestra la hora y, por sala, la charla en curso en verde y la siguiente.
3. El banner muestra `announcement`.
4. Editar `announcement` en GitHub → en ≤ 60 s (+ caché) cambia el banner; el pie dice `datos: GitHub HH:MM`.

**Resultado 9 dic 13:28:** build OK a la primera, flash verificado (hash), pantalla Ahora correcta (captura en `docs/img/tab5-ahora.jpg`). Sin Wi-Fi en ese momento: corrió con la copia integrada, como dice el caso borde.
