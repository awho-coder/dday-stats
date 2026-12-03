# Modo control de zona

Modo de juego al estilo *Control* de Overwatch: los dos equipos se disputan una
zona del mapa y gana el primero que la controla por completo.

## Reglas

1. Al empezar la partida la zona está **bloqueada** (`control_lock` segundos).
2. Cuando se abre, si hay jugadores vivos de **un solo equipo** dentro, ese
   equipo avanza la **captura** (0–100). Con 2 jugadores captura 1,5 veces más
   rápido y con 3 o más, el doble.
3. Si hay jugadores de **ambos equipos**, la zona queda **disputada** y la
   captura se congela.
4. Si el equipo que capturaba se va, la captura se pierde poco a poco. Si entra
   el otro equipo, primero tiene que deshacer el avance del rival.
5. Al completar la captura el equipo pasa a ser **dueño** de la zona: aparece
   su bandera y su **control** sube (`control_holdtime` segundos para llegar al
   100%) mientras tenga jugadores dentro y ningún rival. Si la zona queda
   **vacía**, el control sigue subiendo pero más lento (`control_emptyrate`, por
   defecto a un cuarto). Si queda **disputada**, el control se congela. Nunca baja.
6. Gana el primer equipo que llega al **100%**. Si en ese momento el rival
   todavía tiene una captura en curso, hay **tiempo extra**: el dueño queda en
   99% y tiene que aguantar en la zona hasta borrarla.
7. Con `timelimit`, al terminar el tiempo gana el equipo con más control.

En este modo **no** se gana por kills (`fraglimit` y los `kills` del mapa se
ignoran) ni por puntos de otros objetivos.

Por defecto los jugadores **no tienen granadas** (`control_grenades 0`): no
aparecen con ellas ni pueden recogerlas. Con `control_grenades 1` (o más) se
permite ese máximo por jugador.

La clase **ingeniero no está disponible** (`control_engineer 0`): con su TNT
sería demasiado fácil limpiar la zona. Quien la elige (o un bot, o la clase al
azar) aparece como infantería. El **oficial** se mantiene.

**Ingeniero de remontada:** cuando un equipo llega a **85% de control**
(`control_engineer_at`), el equipo rival puede elegir ingeniero hasta el fin de
la ronda, con equipo reducido: **3 cohetes en total** (1 cargado + 2 de
repuesto, `control_engineer_rockets`), **1 granada** (`control_engineer_grenades`,
también al recoger) y su TNT. Ese equipo recibe un aviso en pantalla. En el
Japón el ingeniero no tiene lanzacohetes, así que solo cambian las granadas.

### Tiempos con los valores por defecto

| Situación | Tiempo |
|---|---|
| Capturar con 1 jugador | 15 s |
| Capturar con 2 jugadores | 10 s |
| Capturar con 3 o más | 7,5 s |
| Control de 0 a 100% con gente del dueño dentro | 120 s (2 min) |
| Control de 0 a 100% con la zona vacía todo el rato | 480 s (8 min) |
| Captura a medias que se pierde si todos salen | 15 s desde 100 a 0 |

En el control, que haya más jugadores del dueño dentro no lo acelera: lo que
cuenta es si hay gente dentro, si está vacía o si está disputada.

## En pantalla

- La primera vez que un jugador aparece en un equipo en el mapa, ve una
  **explicación corta del modo** en el centro de la pantalla (unos 7 segundos;
  también queda en la consola). Dice si no hay granadas ni ingenieros según
  `control_grenades` y `control_engineer`, y desde qué % del rival se
  desbloquea el ingeniero. Los bots no la reciben.
- La columna **POINTS** del HUD pasa a llamarse **ZONA %** y muestra el control
  de cada equipo.
- El contador lateral (**TOMA**) muestra el avance de la captura en curso, con
  el ícono del equipo que captura.
- Los jugadores dentro de la zona ven su **estado en el HUD**, en texto a la
  altura de los mensajes del centro (ZONA BLOQUEADA, ZONA DISPUTADA,
  X CAPTURANDO, X - TIEMPO EXTRA; quién controla ya se ve en "ZONA:" bajo el marcador). Usa el lugar de la imagen de
  objetivos del mapa (stat 16), que en este modo no se muestra.
- **Avisos y kills:** en q2pro cada mensaje en el centro de la pantalla borra
  las notificaciones de arriba (las kills), y cada aviso a todos ocupa una de
  sus 4 líneas. Por eso el modo usa pocos: en el centro solo la explicación,
  "zona abierta", la captura (un solo mensaje por jugador: el equipo que la
  pierde ve "PERDIERON LA ZONA!") y el ingeniero desbloqueado (solo a ese
  equipo); arriba solo "se abre en 10 segundos", los hitos de 50 y 90% y el
  tiempo extra. No hay recordatorio periódico: el dueño está en "ZONA:" y el
  avance en ZONA %. Los jugadores pueden poner `con_notifylines 6` y
  `con_notifytime 5` en q2pro para ver más kills.
- El borde de la zona se marca con chispas cada segundo; el color cambia según
  el dueño (neutral, Aliados o Eje).

## Estadísticas

Con las estadísticas activadas (`stats_log 1`, ver `stats/README.md`) la partida
de control queda registrada con `mode` `control`, y su K/D se puede ver aparte
(separado del de deathmatch). Además se guarda por jugador:

- **Segundos en zona** (`zone_time`): tiempo vivo dentro de la zona con la zona
  ya abierta.
- **Capturas**: cuando un equipo captura la zona, cada jugador de ese equipo que
  estaba dentro suma una captura (evento `obj` de tipo `zone_capture`, que
  también cuenta como objetivo del jugador).

Se consultan con `ladder_zone()` (capturas, minutos en la zona y capturas por
partida). El Elo es uno solo para todos los modos.

## Votación de mapa

El modo control solo se juega cuando un admin lo pide (`control <mapa>` en el
chat del bot, o `control_mode 1` por rcon). Con `control_mode 1`:

- **Rotación:** al terminar un mapa la DLL pasa al siguiente mapa con `.ctl`
  (orden alfabético, vuelve al primero) y **no abre la votación de fin de mapa**.
  Sin ningún `.ctl` en `ents/` se usa `sv_maplist` como antes.
- **Votación de los jugadores:** `vote control <mapa>` (si `vote_modes` incluye `control`) solo acepta
  mapas con `.ctl`; `vote map <mapa>` vuelve al modo normal.
- Si igual se llega a la votación de fin de mapa clásica (`mapvoting 1` sin mapas con `.ctl`), el
  mapa votado arranca en deathmatch: la DLL pone `control_mode 0` al contar los votos.
- Con la votación por secciones (`mapvoting_modes 1`) los mapas con `.ctl` salen en su propia
  sección (`mapvoting_control`, 2 por defecto; 0 la oculta) y, si gana uno, se juega en control.
  Ver [`../VOTACION.md`](../VOTACION.md).

Ver la sección "modos especiales, rotación y nombre del server" de `docs/COMANDOS.md`.

## Cvars del servidor

| Cvar | Por defecto | Descripción |
|---|---|---|
| `control_mode` | `0` | `1` activa el modo (requiere `deathmatch 1`; se aplica al cambiar de mapa). |
| `control_lock` | `30` | Segundos que la zona está bloqueada al empezar. |
| `control_captime` | `15` | Segundos que tarda un jugador solo en capturar la zona. |
| `control_holdtime` | `120` | Segundos de control necesarios para llegar al 100%. |
| `control_emptyrate` | `0.25` | Con la zona vacía, el control del dueño sube a esta fracción de la velocidad normal (`0.25` = un cuarto, `0` = se congela, máximo `1`). |
| `control_engineer` | `0` | `1` permite la clase ingeniero en este modo (con su equipo normal). |
| `control_engineer_at` | `85` | Con `control_engineer 0`: % de control de un equipo que desbloquea el ingeniero al rival hasta el fin de la ronda (`0` = nunca). |
| `control_engineer_rockets` | `3` | Cohetes en total del ingeniero desbloqueado, contando el cargado. |
| `control_engineer_grenades` | `1` | Granadas del ingeniero desbloqueado. |
| `control_grenades` | `0` | Máximo de granadas por jugador en este modo (`0` = sin granadas, `-1` = sin límite, como el juego normal). Se aplica al reaparecer. |

Un mapa sin `.ctl` se juega en modo normal aunque `control_mode` sea 1.

Ejemplo:

```
set deathmatch 1
set control_mode 1
set sv_maplist "invade6"
map invade6
```

## Agregar la zona a un mapa

La zona se define en `ents/<mapa>.ctl` (en el directorio `dday/` del servidor).
Es una copia completa de las entidades del mapa, como los `.ent` y `.ctb`, con
una entidad `objective_control` agregada **al final**:

```
{
"classname" "objective_control"
"origin" "1129 2137 -359"
"obj_name" "Bunker"
"polygon" "816 1872 817 2609 919 2711 976 2695 1251 2425 1449 2294 1455 2048 1201 1810 1092 1708 933 1866"
"height" "160"
}
```

| Clave | Por defecto | Descripción |
|---|---|---|
| `origin` | — | Centro de la zona, a la altura de un jugador parado (no dentro del piso). |
| `obj_name` | `Zona` | Nombre que se muestra en los mensajes. |
| `polygon` | — | Borde de la zona como `x y x y ...` (3 a 32 puntos, en orden). Si está, se ignora `obj_area`. |
| `obj_area` | `192` | Radio horizontal en unidades, si la zona es un círculo (sin `polygon`). |
| `height` | `96` | Diferencia de altura máxima con el centro para contar como dentro. |

En una zona circular solo cuenta un jugador si el centro de la zona lo **ve** (no
se captura a través de paredes). En una zona con `polygon` cuenta todo lo que
esté dentro del borde marcado. Se admite una sola zona por mapa.

Para encontrar coordenadas, con `cheats 1` (se aplica al cambiar de mapa) el
comando `spot` imprime la posición del jugador; también queda en el log del
servidor. La forma más simple de marcar una zona es pararse en el centro y
hacer `spot`, y después recorrer el borde haciendo `spot` en cada esquina. Conviene también poner `"nextmap"` de los
`info_team_start` apuntando a un mapa que tenga `.ctl`.

## Mapas incluidos

| Mapa | Zona |
|---|---|
| `invade6` | **Bunker**: polígono de 10 puntos marcado en el juego alrededor del búnker (el interior no cuenta), equidistante de ambas bases. Archivo: [`ents/invade6.ctl`](../../ents/invade6.ctl). |
| `invade2` | **Patio**: polígono de 8 puntos marcado en el juego, zona chica al aire libre entre ambas bases (≈ 345 × 223 unidades). Archivo: [`ents/invade2.ctl`](../../ents/invade2.ctl). |
| `inland4` | **Iglesia**: polígono de 9 puntos marcado en el juego, alrededor de la iglesia en el centro del mapa (≈ 765 × 435 unidades). Archivo: [`ents/inland4.ctl`](../../ents/inland4.ctl). |
| `eurovilla` | **Torre Central**: polígono de 8 puntos en forma de L marcado en el juego, a la misma distancia de ambas bases (≈ 274 × 495 unidades). Archivo: [`ents/eurovilla.ctl`](../../ents/eurovilla.ctl). |
| `itadday3` | **Puente**: polígono de 8 puntos marcado en el juego sobre el puente del centro del mapa; el río de abajo no cuenta (≈ 520 × 478 unidades). Archivo: [`ents/itadday3.ctl`](../../ents/itadday3.ctl). |
| `townwar` | **Tanques**: rectángulo de 4 puntos marcado en el juego (≈ 708 × 626 unidades). Queda más cerca de los Aliados (≈ 1950 contra 2520 unidades en línea recta). Archivo: [`ents/townwar.ctl`](../../ents/townwar.ctl). |
| `townwar2control` | **Plaza**: rectángulo de 4 puntos marcado en el juego (≈ 585 × 339 unidades), centro calculado. Queda algo más cerca del Eje (≈ 1810 contra 1970 unidades de media a los spawns). Archivo: [`ents/townwar2control.ctl`](../../ents/townwar2control.ctl). |
| `invade2control` | **Centro**: polígono de 15 puntos marcado en el juego, entre ambas bases, con dos niveles de altura que cuentan (≈ 556 × 383 unidades), centro calculado. Queda más cerca del Eje (≈ 2110 contra 2580 unidades de media a los spawns). Archivo: [`ents/invade2control.ctl`](../../ents/invade2control.ctl). |

Los bots no buscan la zona: juegan como en un mapa de kills.

## Probar en un servidor

Para pasar un servidor en marcha al modo control y volver, por rcon:

```
rcon set control_mode 1
rcon set sv_maplist "invade6"
rcon map invade6
```

```
rcon set control_mode 0
rcon set sv_maplist "dday2"
rcon map dday2
```

`control_mode` se aplica al cambiar de mapa, así que siempre va seguido de
`map`. Con `control_mode 1` la rotación la decide la DLL (mapas con `.ctl`);
al volver a `control_mode 0` hay que restaurar `sv_maplist` (el bot lo hace
con `normal`).

Para actualizar el DLL, **no** copiar encima de `gamex86_64.so` con el servidor
corriendo: el proceso tiene el archivo cargado en memoria y se cae
(`SIGSEGV`) en el siguiente cambio de mapa. Copiar a un archivo temporal y
reemplazar con `mv` (el proceso sigue usando el archivo viejo hasta reiniciar),
o detener el servicio antes de copiar.

## Prueba con jugadores (4 de octubre de 2026)

Primera prueba en el servidor de prueba, en `invade6`, con 5 a 7 jugadores y
bots, entre las 19:55 y las 21:29 (hora de Chile).

- Se jugaron 4 rondas completas en modo control y todas terminaron por la zona
  (3 para Aliados, 1 para el Eje). En una la zona cambió de dueño 11 veces en
  9 minutos. Ninguna ronda en modo control terminó por kills.
- Valores usados: primero `control_lock 5`, `control_captime 5` y
  `control_holdtime 15` para probar rápido; después los valores por defecto
  (30 / 15 / 120), que dieron rondas de 4 a 9 minutos.
- Sin errores ni caídas con el modo activo.
- A los jugadores les gustó, y entendieron rápido la regla de que con más
  gente en la zona se captura más rápido.

Lo que quedó pendiente:

- **El interior del búnker no cuenta como zona.** Un jugador lo preguntó en la
  partida. Es intencional (desde adentro sería muy fácil defenderla), pero no se
  ve en el juego: conviene avisarlo o marcarlo mejor.
- **Hay un solo mapa.** Los jugadores pidieron más mapas con zona.
- **Los bots no van a la zona**, así que con pocos jugadores la ronda se alarga
  hasta que alguien la captura.
