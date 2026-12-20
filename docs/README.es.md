# GTAVI Master para vodka

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | [Français](README.fr.md) | **Español** | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Un trainer para el modo de un jugador de GTA VI en Windows x64 que funciona con los runners [vodka](https://github.com/skuza-oss/vodka) (larp) y [VIctory](https://github.com/Marvisak/VIctory). Está pensado para la build Scarlett `1.0.2.1`. Es un fork de [oakboat/gta6master](https://github.com/oakboat/gta6master) adaptado a vodka.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Si el trainer hizo tu partida más divertida, invítame un café. Así las actualizaciones siguen llegando. ¡Muchas gracias por tu apoyo! ❤️</p>

<p align="center">
  <img src="images/menu-favorites.png" alt="Favoritos" width="49%">
  <img src="images/menu-vehicle.png" alt="Vehículo" width="49%">
</p>

## Inicio rápido

1. Abre `vodka.exe` y carga el modo Historia.
2. Ejecuta `gta6master.exe`. Mantén `gta6master.dll` y `gta6master-cli.exe` en la misma carpeta.
3. El trainer se inyecta solo en `vodka.exe`. Para elegir una ventana tú mismo, desactiva **Opciones > Inyectar automáticamente en vodka.exe**, selecciona la ventana y haz clic en **Inyectar DLL**.
4. En el juego, pulsa **Insert** o **Inicio** (Home) para abrir el menú. Pulsa **Esc** o haz clic en **X** para cerrarlo.
5. Para quitar el trainer sin cerrar el juego, haz clic en **Descargar DLL** o simplemente cierra `gta6master.exe`. Al cerrar el loader, el trainer se descarga de todos los juegos en los que se inyectó.

Inyecta en `vodka.exe`, no en `vodka-launcher.exe`. Mientras el menú está abierto, el juego deja de leer el teclado y el ratón.

## Novedades de este fork

- **Búsqueda.** Escribe en el cuadro **Buscar (Ctrl+F)** de la parte superior del menú para encontrar cualquier opción de cualquier pestaña. Las casillas se activan directamente en los resultados; los demás resultados abren su pestaña y resaltan el control. Haz clic en el cuadro vacío para ver tus búsquedas recientes.
- **Favoritos.** Haz clic en la estrella ☆ junto a una opción para añadirla a favoritos. La pestaña **Favoritos** aparece en cuanto tienes al menos uno. Arrastra un favorito por su asa, o usa sus flechas, para cambiar el orden.
- **Activar favoritos al iniciar.** En la pestaña Favoritos, marca **Activar automáticamente las opciones favoritas al iniciar el trainer**. Cuando el juego esté listo, tus favoritos se activan uno a uno. Se activan en el orden de la lista; desactiva el botón ▶ de un favorito para que quede desactivado al iniciar.
- **Inyección automática.** El loader se inyecta en `vodka.exe` en cuanto lo encuentra. Espera a que el juego lleve unos 15 segundos en marcha. Si descargas el trainer a mano, no se vuelve a inyectar en la misma ventana del juego.
- **Pausa mientras el menú está abierto.** Activa **Opciones > Pausar el juego (Esc) antes de mostrar el trainer** en el loader. Al abrir el trainer con su tecla, primero se pulsa Esc en el juego, y al cerrar el menú se vuelve a pulsar Esc para reanudarlo. Úsalo solo cuando el juego no esté ya en pausa, o Esc lo reanudará.
- **Se aparta después de inyectar.** El loader se oculta en el área de notificación (los iconos junto al reloj) cuando el trainer está inyectado. Haz clic en su icono para volver a abrirlo, o haz clic derecho en él para cerrar el loader. Desactívalo con **Opciones > Minimizar el loader después de inyectar**.
- **Inicio desde la carpeta de mods de vodka.** Activa **Opciones > Mantener una copia en la carpeta de mods de vodka** en el loader y el trainer se inicia con el juego, sin `gta6master.exe`. El loader encuentra vodka si está abierto; si no, pide su carpeta. Actualiza la copia cada vez que se inicia, así que ábrelo de vez en cuando para recibir versiones nuevas. Un trainer desactivado en vodka sigue desactivado. Desactiva la opción para quitar la copia.
- **Mando.** Mantén **RT (R2)** y pulsa **cruceta izquierda** para abrir o cerrar el menú. La cruceta recorre el menú, **A (×)** selecciona, **B (○)** vuelve atrás o cierra el menú, **LB / RB (L1 / R1)** cambian de pestaña e **Y (△)** añade o quita de favoritos el elemento resaltado. En un control deslizante, la cruceta izquierda / derecha cambia el valor. Puedes desactivar el atajo en **Ajustes**.
- **Actualizaciones automáticas.** Al iniciarse, el loader busca una versión nueva en GitHub, muestra las novedades y pregunta antes de instalarla. Comprueba la descarga, descarga el trainer del juego, reemplaza sus archivos y se reinicia. Puedes desactivarlo con **Opciones > Buscar actualizaciones al iniciar** o comprobar a mano con **Opciones > Buscar actualizaciones ahora**. Una versión rechazada no se vuelve a ofrecer al iniciar.
- **Más idiomas.** Inglés, chino simplificado, alemán, francés, español, italiano, portugués de Brasil, neerlandés, japonés y árabe.
- **Descarga al cerrar.** Cerrar `gta6master.exe` descarga el trainer de los juegos en los que se inyectó.
- **Icono del trainer.** Los programas usan el icono de GTA VI con una insignia «T» roja.
- Las teclas del menú evitan los atajos F5–F10 de vodka: **Insert**/**Home** abren el menú y **End** teletransporta al punto de ruta. Puedes cambiarlas en **Ajustes**.
- Casilla **Modo dios** en la pestaña **Jugador** y **Munición infinita (todas las armas)** en la pestaña **Armas**.

## Funciones

| Pestaña | Destacado |
| --- | --- |
| Jugador | Modo dios, salud y blindaje, resistencia ilimitada, nivel de búsqueda y nunca buscado, correr rápido, invisibilidad, sin ragdoll, muerte de un disparo, pistola de teletransporte |
| Vehículo | Generar entre 329 modelos por categoría, con favoritos y recientes, pintura (color principal y secundario), reparación y reparación automática, impulso, nitro, neumáticos antibalas, combustible infinito, puertas, luces, extras |
| Armas | Obtener y equipar armas, colecciones de armas, recarga de munición y munición infinita |
| Trucos del juego | Los trucos del propio juego, combinables: sin daño por caída, munición incendiaria, escopeta explosiva, filtros de pantalla, dinero, blindaje, paracaídas, hora y clima, vehículos de truco |
| Teletransporte | Teletransporte al punto de ruta y automático, ubicaciones guardadas, coordenadas, deshacer teletransporte |
| Mundo | Hora y clima, velocidad del juego (0.1x-2x), densidad de tráfico y peatones, apagón, acciones en la zona cercana |
| Progreso | Rangos del personaje, perfil criminal y puntuación, relación (ambos se pueden bloquear), dinero y depósitos bancarios en BuckMe |
| Scripts | Tus propias pestañas y automatizaciones en Lua |
| Ajustes | Idioma, teclas del menú y tecla del punto de ruta, velocímetro superpuesto y unidad, registro |

El noclip no está incluido: en el runner vodka cerraba el juego ([#9](https://github.com/dliedke/gta6master-vodka/issues/9)). Usa el noclip del mod [Kerosene](https://github.com/ACDevkit/Kerosene).

La interfaz está disponible en inglés, chino simplificado, alemán, francés, español, italiano, portugués de Brasil, neerlandés, japonés y árabe. Por defecto sigue el idioma de visualización de Windows y, si no está disponible, usa inglés. Para elegir otro, usa **Idioma** en el loader. Tu elección, tus favoritos y tus ajustes se guardan para tu cuenta de Windows.

## Scripts de Lua

Coloca archivos `.lua` en `%LOCALAPPDATA%\gta6master\scripts` y haz clic en **Recargar scripts** en la pestaña **Scripts**. Los scripts pueden añadir pestañas, activar opciones del trainer, llamar a Natives del juego y leer memoria. Consulta la [referencia de Lua](lua-scripting.md) (en inglés) y los [ejemplos](../examples/).

## Línea de comandos

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## Solución de problemas

- Los registros están en `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. La sección **Registro** de la pestaña **Ajustes** muestra los últimos mensajes.
- Si las opciones siguen en gris, el juego aún está cargando. Espera un momento. El trainer sigue reintentando durante unos minutos tras la inyección.
- Muchas funciones no se han probado a fondo en el juego. Informa de cualquier cosa que no funcione bien.

## Compilación

Necesitas Visual Studio con la carga de trabajo «Desarrollo para el escritorio con C++» y CMake 3.24 o posterior.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Los programas se generan en `build\bin\Release`. GitHub Actions también genera un ZIP de Release en cada push a `main`.

## Créditos

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)**, de oakboat y colaboradores, es el trainer original. Casi todo lo que hay aquí viene de ese proyecto. Dale una estrella y apóyalo.
- **[vodka](https://github.com/skuza-oss/vodka)** y **[VIctory](https://github.com/Marvisak/VIctory)** son los runners con los que funciona el trainer.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** y **[Lua](https://www.lua.org/)** se usan bajo sus propias licencias, que se incluyen en el ZIP de la release.

## Consejo: el final feliz

GTA VI tiene un final feliz, **Two Years Later** (Dos años después), en el que Jason y Lucia sobreviven y siguen juntos con su hijo. Abajo hay spoilers del final de la historia.

<details>
<summary>Cómo conseguir el final <b>Two Years Later</b></summary>

**1. Antes de la última misión**

| Requisito | Necesario | En el trainer |
| --- | --- | --- |
| Relación | 🔥 Nivel máximo (4/4) | Pestaña **Progreso**: pon **Puntos de relación** en 100, pulsa **Fijar** y activa **Bloquear la relación** |
| Perfil criminal de Jason | Profesional | Pestaña **Progreso**, **Jason**: elige **Profesional** en **Perfil de Jason** y activa **Bloquear el perfil de Jason** |
| Perfil criminal de Lucia | Profesional | Pestaña **Progreso**, **Lucia**: elige **Profesional** en **Perfil de Lucia** y activa **Bloquear el perfil de Lucia** |
| Ahorro familiar en BuckMe | 2.000.000 $ | Pestaña **Progreso**, **Dinero y ventajas**: deposita el dinero y luego pásalo al ahorro familiar en el juego |

El dinero tiene que estar en el ahorro familiar. El dinero de las cuentas personales no cuenta.

**2. Decisiones en la misión final**

1. Dispara a Méndez y rechaza su trato.
2. En el puente, elige **Swim for It** (Huir nadando).
3. Cuando aparezca **Exit** (Salir), baja del coche con Lucia antes de que se acabe el tiempo.
4. Jason tiene que salir desarmado.

**3. ¿Qué pasa en el final feliz?**

Jason es arrestado y Lucia logra escapar. Dos años después, usa el dinero para conseguir su libertad y los dos se van juntos con su hijo.

Si ya terminaste la historia, no hace falta empezar de nuevo. Después de los créditos todavía puedes mejorar los perfiles criminales y ahorrar dinero. Pero el nivel de relación queda fijo, así que puede que necesites una partida guardada anterior.

</details>
