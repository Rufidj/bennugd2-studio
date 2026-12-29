# Mapas .wld con capas: diseño

Estado: **aprobado**; en implementación por fases. Fecha: 2026-12-28.

Objetivo: seguir cargando los .wld de DIV Games Studio 2 tal cual y añadir un formato nuevo, con la misma
extensión, que admita varias plantas (capas), puertas, ascensores, escaleras, texturas animadas, cristales,
objetos 3D y el resto del motor. Se edita en editor3d (Linux y Windows) con un modo «planta».

---

## 1. Punto de partida

**El cargador actual** ([libmod_3d_wld.c](../../libmod_3d/src/libmod_3d_wld.c)):
- Lee el bloque compilado del .wld de DIV: puntos, regiones (suelo, techo, texturas), paredes (dos lados,
  tres texturas), banderas y datos generales.
- Las paredes forman un grafo plano. Cada cara del grafo es un trozo de suelo de una región, con agujeros
  (pilares, fosos). Suelos y techos se triangulan; cada pared se levanta según las alturas de sus dos lados.
- El resultado son mallas 3D normales del motor, con colisión Jolt y luces automáticas.

**El límite:** en cada punto (x, z) hay un solo suelo y un solo techo. Es una limitación de los datos, no
del motor: no caben habitaciones superpuestas, puentes ni rampas.

**La idea central del diseño: una capa es exactamente un mapa de DIV.** Cada capa es un grafo plano como
el de ahora, y el código que ya convierte un mapa de DIV en mallas sirve para cada capa sin cambios. Un .wld
de DIV es un mapa de una sola capa. Lo nuevo es lo que pasa *entre* capas.

## 2. Cómo lo resolvieron otros

| Sistema | Cómo apila plantas | Qué aprendemos |
|---|---|---|
| DIV 2 (modo 8) | no apila: un suelo por punto | la base, y lo que hay que superar |
| Doom | no apila; GZDoom añade «suelos 3D» con sectores de control | funciona, pero editar sectores de control es incómodo: el usuario no ve lo que dibuja |
| Build (Duke Nukem 3D) | trucos con portales; EDuke32 añade TROR («true room over room»): sectores unidos por techo y suelo | apilar sectores enlazados es lo natural; en Build cuesta porque el dibujo es por portales |
| Marathon | polígonos que se solapan en el plano | el solape solo da problemas si el motor dibuja por portales |
| Editores de bloques (TrenchBroom, Hammer) | todo es 3D libre con bloques | muy potente, pero se pierde la sencillez de dibujar una planta |

Nuestro motor dibuja mallas 3D de verdad, sin portales, así que no tenemos las restricciones de Build ni
de Marathon. Cogemos lo cómodo de cada uno: **dibujar en planta como DIV, apilar plantas como TROR y
verlo en 3D en vivo**.

## 3. Modelo de datos

### 3.1 Mapa
- Lista ordenada de **capas** (Planta 0, Planta 1…).
- Lista de **texturas** y **materiales** (sección 3.5).
- Lista de **objetos** (entidades del motor: modelos, luces, zonas, sonidos, puntos de salida…), cada uno
  anclado a una capa.
- Datos generales: nombre, cielo, niebla, luz ambiente, unidades.

**Unidades:** metros del motor, en coma flotante, con Y hacia arriba. Desaparecen la escala 1/40 y el
`FIN_GRID - y` de DIV: el conversor los aplica una sola vez al importar.

### 3.2 Capa
- Nombre, **elevación** (altura base en metros), visible y bloqueada (solo para el editor).
- Su propio grafo plano: **vértices**, **paredes** y **sectores**. Dentro de una capa rigen las reglas de
  DIV: las paredes no se cruzan y cada zona pertenece a un solo sector.
- Entre capas no hay reglas de solape: una capa puede tener cualquier forma encima de otra.
- Los vértices **no se comparten** entre capas. Para que las paredes de dos plantas coincidan, el editor
  ajusta los vértices a los de la capa de abajo (sección 6.3). Compartirlos ataría las plantas entre sí:
  mover una pared de la planta baja movería la de arriba.

### 3.3 Sector (la «región» de DIV)
- Altura de suelo y de techo, **relativas a la elevación de su capa**. Subir una planta entera es cambiar
  un solo número.
- Texturas de suelo y techo, luz del sector, etiqueta (`tag`, como en DIV) para que los scripts lo
  encuentren.
- **Indicadores:**
  - `sin_techo`: no se dibuja techo, se ve lo de arriba (huecos de escalera, patios, atrios).
  - `sin_suelo`: no se dibuja suelo (pozos que bajan a la capa de abajo).
  - `cielo`: el techo es cielo (como en DIV).
- **Grosor de losa** (forjado): en capas por encima de la 0, el suelo es un bloque macizo con cara
  superior, cara inferior y cantos. Así se ve el techo de la planta de abajo y la fachada no tiene rendijas.
  Por defecto 0,25 m; 0 en la planta baja.
- **Bloque** (muro grueso, pilar, pretil): un sector macizo (suelo = techo) con grosor de losa. Se dibuja
  como una caja: cara de arriba a la altura del suelo, cara de abajo `grosor` más abajo y cantos. Los
  sectores de alrededor ven sus lados como paredes. Así las paredes tienen grosor de verdad (casa de
  ejemplo: 0,2 m) y los huecos de puerta muestran el canto. Hecho en el motor (fase 2).
- **Pendiente** (fase posterior, sección 8): plano de suelo o techo inclinado, como en Build. Da rampas.
- **Movimiento** opcional (sección 5): puertas y ascensores.

### 3.4 Pared
- Dos vértices; sector a cada lado (o vacío).
- Texturas superior, central e inferior, desplazamiento de textura, como en DIV.
- La textura **central** de una pared entre dos sectores es la de rejas y ventanas: con un material
  transparente es un **cristal** (sección 3.5).
- Indicadores: `maciza` (colisión aunque tenga hueco), `doble_cara`, `sin_colision`.

### 3.5 Texturas y materiales
- **Textura:** un gráfico de un FPG (como ahora, con `fpg_load` en BennuGD3) o un archivo de imagen.
- **Textura animada:** lista de gráficos con fotogramas por segundo, o desplazamiento continuo de UV
  (cascadas, cintas, agua). Lo resuelve el material, así que vale para suelos, techos y paredes.
- **Material:** textura y además lo del motor: transparencia y opacidad (cristal), brillo y rugosidad,
  emisivo (pantallas, neones), mapa de normales y relieve.

## 4. Lo que pasa entre capas (la parte difícil)

**Implementado en la fase 2** con esta regla, que evita tener que recortar polígonos entre capas: **cada capa vive
en su franja de alturas** (los techos de una capa llegan como mucho a la cara inferior de las losas de la de arriba).
Así:
- la losa dibuja su cara inferior (1 cm más arriba, para no parpadear contra un techo de abajo a la misma altura) y
  sus cantos hacia el vacío (fachada, con el gráfico de la pared) y hacia los huecos (con el de la losa);
- un hueco es un sector sin gráfico de suelo; un techo sin gráfico está abierto hacia arriba;
- la escalera sube dentro de la capa de abajo, bajo techo abierto, y su último peldaño es el canto de la losa;
- un antepecho es una franja cuyo suelo es la parte de arriba del antepecho y cuya losa baja hasta la cara inferior
  del balcón.

Ejemplo completo: `libmod_3d/tools/wld_gen/casa.py`. Lo que sigue es el análisis original.


Esto es lo que hay que estudiar bien. Casos y su regla:

| Caso | Regla |
|---|---|
| Un sector de la planta 1 encima de uno de la 0 | se dibujan el techo de abajo y la losa de arriba (cara inferior incluida) |
| Losa por debajo del techo de abajo (se meten uno en el otro) | el editor lo marca en rojo; al construir se recorta el techo de abajo |
| Hueco entre el techo de abajo y la losa | se ve como cámara de aire; el editor ofrece «ajustar el techo a la losa» |
| Fachada | cada planta levanta sus paredes exteriores y la losa pone su canto: la fachada sale continua sin trabajo extra |
| Balcón (losa que sobresale de la planta de abajo) | sale solo: la losa tiene cantos y cara inferior |
| Hueco de escalera o atrio | en la planta de arriba no hay sector en esa zona y abajo el sector lleva `sin_techo` y su techo sube hasta el de arriba; lo crea una herramienta, no a mano |
| Pozo hacia abajo | sector con `sin_suelo` encima de un sector de la capa inferior |

**Comprobaciones** que el editor muestra en un panel (clic para ir al sitio):
- Paredes que se cruzan dentro de una capa, sectores sin cerrar, techo por debajo del suelo.
- Losas que se meten en el techo de abajo.
- Huecos de escalera sin escalera debajo, ascensores sin hueco encima.
- Zonas donde no cabe el personaje (techo a menos de su altura).

**Consultas desde los scripts.** Hoy `G3D_WLD_FLOOR(x, z)` da el único suelo. Con capas hay varios suelos
por punto, así que se añade la altura de referencia:
- `G3D_WLD_FLOOR_AT(x, y, z)`: el suelo más alto por debajo de y.
- `G3D_WLD_CEIL_AT(x, y, z)`: el techo más bajo por encima de y.
- `G3D_WLD_SECTOR_AT(x, y, z)`: el sector donde está el punto (para etiquetas y zonas).

`G3D_WLD_FLOOR(x, z)` se mantiene y busca en la capa 0, para que los programas viejos sigan funcionando.

## 5. Puertas y ascensores

**Por qué es lo más delicado:** hoy todo el mapa es una malla estática. Lo que se mueve tiene que ir en su
propia entidad (para moverlo sin rehacer mallas) y con su propio cuerpo de colisión.

**Sector móvil:** qué se mueve (suelo, techo o los dos), alturas de origen y destino, velocidad, espera
antes de volver, sonido, y **disparador**: tecla de usar delante, entrar en una zona, una regla de editor3d
o una llamada desde el script por etiqueta (`G3D_WLD_MOVER_START(tag)`).

- **Puerta vertical** (como en Doom): el sector de la puerta es un bloque que sube hasta meterse en el
  techo. El bloque se encoge desde abajo en vez de desplazarse, para no atravesar la losa de la planta de
  arriba. La textura va fija al mundo, así que se desliza como en Doom en vez de aplastarse.
- **Puerta de modelo:** un objeto 3D (glTF) con bisagra o corredera, para puertas que giran. Es un objeto
  normal con un comportamiento; no necesita nada del formato.
- **Ascensor:** el suelo del sector es una plataforma (losa con cantos) que viaja dentro de su hueco. El
  hueco son paredes estáticas desde el suelo de la planta de abajo hasta el techo de la de arriba, y en la
  planta de arriba no hay sector sobre él. Así la plataforma nunca atraviesa nada.

**Trabajo nuevo en el motor** (no existe hoy):
- Cuerpos **cinemáticos** en Jolt: hoy solo hay estáticos y dinámicos.
- Que el personaje vaya **montado** sobre una plataforma que se mueve (heredar su velocidad) y que una
  puerta que baja no lo atraviese (empujarlo o pararse).

## 6. Editor: modo planta en editor3d

### 6.1 Por qué editor3d y no el editor de DIV
- El editor de DIV del repositorio es GPL-3.0 y vive dentro de la interfaz de DIV (era DOS). Usarlo
  obligaría a hacer el editor GPL-3.0 y supondría reescribirlo casi entero.
- editor3d ya tiene visor 3D con el motor, objetos, luces, reglas, procesos, HUD y editor de código, y
  compila en Linux y Windows. Solo le falta dibujar en planta.
- El editor de DIV sirve de **referencia de manejo**, no de código.

### 6.2 Dónde va el código
- **Núcleo C compartido en libmod_3d (MIT):** estructura del mapa con capas, leer y guardar los dos
  formatos, operaciones de edición (añadir vértice, partir pared, dibujar sector, borrar) y comprobaciones.
  Así el motor y el editor usan el mismo código y lo que ve el editor es lo que carga el juego.
- **Editor:** archivos nuevos (`planta.cpp/.h`) en vez de crecer `main.cpp`, que ya tiene 15 000 líneas.

### 6.3 Manejo
- **Vista planta** 2D con rejilla, ampliación y desplazamiento, y **vista 3D** en vivo al lado (o
  alternando con una tecla). Lo que se dibuja aparece en 3D al momento.
- **Panel de capas:**
  - lista con ojo (visible) y candado (bloqueada);
  - «Nueva capa encima»: pide elevación (por defecto, el techo más alto de la capa actual) y **ofrece copiar
    el contorno** de la capa de abajo, que es lo habitual en un edificio;
  - duplicar, subir o bajar en la lista, borrar;
  - cambiar la elevación mueve la planta entera.
- **Capa de abajo en transparencia** (papel cebolla) y ajuste de vértices a ella, para alinear muros.
- **Herramientas:**
  - dibujar sector: se cierra al volver al primer punto; dibujar dentro de otro sector lo parte, como en DIV;
  - mover vértice, pared o sector; partir pared; borrar;
  - pintar textura: paleta con los gráficos del FPG, y clic en suelo, techo o pared, en planta o en 3D;
  - alturas: arrastrar suelo o techo directamente en la vista 3D;
  - escalera, hueco, puerta, ascensor y cristal (sección 7);
  - colocar objeto: modelos, luces y el resto, como en editor3d.
- **Deshacer y rehacer** en todo.
- **Abrir un .wld de DIV:** se convierte a una capa. «Guardar» escribe el formato nuevo y avisa de que DIV
  ya no podrá abrirlo; «Guardar como» permite elegir otro nombre.
- **Jugar:** botón que lanza el mapa con el motor, como el resto de editor3d.

### 6.4 Estado (fase 3, 2026-12-28)

Hecho en `editor3d/src/planta.cpp` sobre el núcleo `libmod_3d_wldedit.c`:

- **Núcleo de edición** (`g3d_wldedit_*`): dibujar sector o bloque, mover vértice, partir pared, borrar, unir,
  copiar y quitar capas. Cada operación deja el mapa limpio: el contorno se corta en los vértices y cruces que ya
  existen, cada trozo recibe la pareja de sectores correcta, y al final las paredes se renombran con lo que el
  cargador verá (`g3d_wld_plan_wall_sides`, consulta exacta, sin muestrear). Una operación que dejaría paredes
  cruzadas se rechaza y el mapa no cambia. Prueba: `tests/test_wld_edit.c`, con un fuzz aleatorio.
- **Cargador:** el voto que da sector a cada cara va de fuera adentro (por área); un sector rodeado por otro ya no
  empata. Los mapas de DIV salen idénticos.
- **Editor:** modo «Planta» con capas (ojo, candado, elevación, nueva encima copiando el contorno), papel cebolla
  de la capa de abajo, ajuste a vértice, pared o rejilla, colores por altura, propiedades de sector, pared y
  bandera, paleta del FPG, pintar, problemas, deshacer y rehacer, abrir DIV, guardar, y **Jugar** con BennuGD3 o
  BennuGD2 (escribe y compila un `jugar.prg` en la carpeta temporal).
- **Pruebas sin manos:** `EDITOR_PLANTA_GUION=archivo` ejecuta órdenes (`sector`, `bloque`, `capa_nueva`,
  `pintar`, `jugar`…), una por fotograma. Con un guion se dibujó la casa de la fase 2: mismos 19 sectores y
  59 paredes en planta baja, mismas alturas en los 528 puntos de muestra y la misma malla salvo el orden de los
  triángulos; se jugó en BennuGD3 y BennuGD2, subiendo la escalera.

Con el edificio de oficinas de prueba (`~/Escritorio/DemoWLD/oficina_src`, 3 plantas + azotea, dibujado por guion)
salieron y se arreglaron:
- **Bloques bajos** (barandillas, mostradores) bajo un techo se dibujaban como una pared hasta el techo: un bloque
  (macizo con losa) es una caja y por encima no se dibuja nada. Los sectores macizos de DIV, sin losa, siguen siendo
  columnas.
- **Luces automáticas** en pasos de puerta y ventanas (sectores de menos de 1 m²): ya no llevan luz propia.
- **Textura de las paredes al dibujar:** una pared con un bloque o el vacío al otro lado solo la ve el sector nuevo y
  toma su textura; una entre dos salas es compartida y conserva la suya.
- **Comprobación de huecos bajo forjado:** solo con el forjado inmediatamente superior y solo si el hueco se ve
  (algún vecino no llega hasta el forjado).
- **BennuGD2:** las texturas del FPG salían en blanco (con sdl-gpu el gráfico vive en la GPU); se leen con
  `bitmap_update_surface`.

Pendiente para después: elegir y arrastrar alturas en la vista 3D, pintar en 3D.

### 6.5 Estado (fase 4, 2026-12-28)

Hecho en el núcleo C (`libmod_3d_wldmap.c`, `libmod_3d_wld.c`, `libmod_3d_wldedit.c`) y en el modo planta:

- **Texturas del mapa** (bloque `TEXS`): un código propio (el editor usa 1000 en adelante) que es un gráfico del
  FPG con propiedades, una animación o una imagen suelta:
  - *gráfico* (`first`, 0 = el mismo código) con **opacidad**: entre 0 y 1 es un cristal, que se dibuja mezclado,
    no da sombra ni entra en el trazado de rayos (`G3DMesh.blend_alpha`);
  - *animada*: los gráficos `first .. first + count - 1` a `fps`. Las mallas usan una textura propia a la que
    `g3d_wld_frame_anim` (lo llama el motor cada fotograma) le cambia la imagen; reconstruir el mapa reutiliza la
    misma (el editor reconstruye a menudo);
  - *imagen* (PNG, JPG…): ruta relativa a la carpeta del mapa (`G3DWldMap.dir`, no se guarda: la pone quien
    lo abre). El motor la carga con `g3d_wld_set_file_loader`; *Jugar* del editor copia las imágenes junto al
    mapa temporal.
- **Paneles** (`WALL.flags` & `G3D_WLD_WALL_PANE`): la textura central de una pared entre dos sectores abiertos
  tapa el hueco desde el suelo más alto al techo más bajo, una sola vez (no por las dos caras). Con una textura de
  cristal es una ventana o una mampara; el alféizar y el dintel siguen con las texturas inferior y superior.
- **Escalera** (`g3d_wldedit_stair`): un rectángulo y hacia dónde sube; peldaños de 35 cm como mucho hasta el suelo
  de la capa de encima (el último peldaño es el canto del forjado). Los peldaños copian el sector de plantilla (sin
  techo; en una planta alta, macizos hasta el forjado) y en la capa de encima el rectángulo pasa a ser hueco. Todo o
  nada.
- **Hueco** (`g3d_wldedit_hole`): un polígono; en esta capa sin suelo y en la de abajo sin techo.
- **Editor:** herramientas *Escalera* (arrastrar; R gira; enseña los peldaños que saldrán) y *Hueco* (como
  Sector); casilla *Panel (cristal, reja)* en la pared; sección *Texturas del mapa* en el panel Texturas (Cristal,
  Animada, PNG… con su opacidad, fotogramas y velocidad); las texturas del mapa salen también en los selectores.
  Órdenes de guion: `escalera x0 z0 x1 z1 dir`, `hueco pts`, `panel x z código`,
  `textura código tipo primero cuántos fps opacidad [ruta]`.
- **Comprobación:** `DemoWLD/edificio4.wld` (fuentes en `edificio4_src/`, generado por el guion del editor):
  casa de dos plantas con azotea, ventanas de cristal en las dos plantas, despacho de cristal con su puerta,
  escalera hecha con la herramienta, estanque de agua animada y un cartel PNG. 0 problemas en la comprobación.

Pendiente: el canto del forjado que se ve por el hueco de una escalera junto a una fachada sale con la textura de
la fachada (la del bloque).

### 6.6 Estado (fase 5, 2026-12-28)

Hecho en el núcleo C y en el modo planta. Lo que se mueve no va en una entidad aparte (lo que proponía la sección
5): va en el mismo modelo, en submallas propias que se rehacen en la CPU al moverse, y la colisión son cajas del
controlador de personaje, no cuerpos cinemáticos de Jolt.

- **Sector móvil** (campos nuevos al final de `SECT`: `move`, `move_to`, `move_speed`, `move_wait`; 0 = quieto,
  como antes):
  - *Puerta* (`G3D_WLD_MOVE_DOOR`): el techo baja hasta el suelo (cerrada; así arranca) y sube hasta `ceil_h`.
  - *Plataforma* (`G3D_WLD_MOVE_LIFT`): el suelo va de `floor_h` a `move_to`. El techo del hueco sube con ella si
    estaba abierto.
  - *Cabina* (`G3D_WLD_MOVE_CABIN`), el ascensor cerrado: suelo, techo y paredes van juntos y paran en cada capa
    que haya entre `floor_h` y `move_to`. Sus **puertas de rellano** son las puertas con su misma etiqueta: se abren
    al llegar a esa planta, y la cabina no arranca hasta que se han cerrado.
  - *Corredera* (`G3D_WLD_MOVE_SLIDE`): el sector es un paso (su techo no se mueve) y la hoja, una caja 3 cm más fina
    por cada cara que el muro, se desliza a lo largo del lado más largo del sector hasta meterse en la pared de al
    lado. Va en dos hojas desde el centro o en una sola hacia -x/-z (`G3D_WLD_MOVE_SLIDE_NEG`, 0x200) o hacia +x/+z
    (`_POS`, 0x400). Velocidad por defecto: 1 m/s. El gráfico de la hoja es el central de la pared entre la puerta y
    la sala (si no, el de arriba). Choca con una caja por hoja y no se cierra sobre nadie. Las puertas de rellano de
    la herramienta *Ascensor* son correderas de dos hojas, como las de verdad.
  - `G3D_WLD_MOVE_AUTO` (bit 0x100): la puerta se abre al acercarse alguien y la plataforma sube al pisarla.
    `move_wait`: segundos antes de volver sola (0 = hasta que se use otra vez). Velocidad por defecto: 2 m/s.
- **Construcción:** la parte estática se hace con el móvil «lo más abierto» (puerta abierta, plataforma abajo).
  Las paredes contra macizo o vacío son estáticas; las que dan a vecinos abiertos son dinámicas y se rehacen al
  moverse. Cada submalla dinámica tiene un tamaño fijo (muestreado en cada altura donde cambia algo) y se rellena
  con vértices degenerados. Van marcadas `wld_dynamic`: fuera del colisionador estático de Jolt y del trazado de
  rayos.
- **Colisión:** cajas AABB por móvil en el controlador de personaje (`g_boxes`). Con Jolt el suelo es el más alto
  de los dos (`box_ground`), así el personaje va montado en la plataforma o la cabina. Una puerta que baja se da la
  vuelta si hay alguien debajo.
- **Juego:** `G3D_WLD_USE(x, y, z, alcance)` usa lo más cercano: una puerta se abre o se cierra; la puerta de
  rellano llama a su cabina; dentro de la cabina, va a la planta siguiente (sube, y desde arriba baja).
  `G3D_WLD_MOVER_START(etiqueta)` dispara los de esa etiqueta; `G3D_WLD_LIFT_CALL(etiqueta, planta)` manda la cabina
  a una planta (para una botonera hecha en el juego) y `G3D_WLD_LIFT_STOP(etiqueta)` dice en qué planta está.
- **Botonera:** la cabina guarda todas las plantas pulsadas (`calls`, un bit por parada) y las atiende como un
  ascensor de verdad: primero las que le pillan de camino, luego da la vuelta. Con algo pendiente, sus puertas
  abiertas esperan como mucho 1,5 s. Para el panel del juego están `G3D_WLD_LIFT_AT` (en qué cabina estás),
  `_STOPS`, `_FLOOR` (lo que enseña el visor), `_DIR` y `_CALLS` (botones encendidos). `G3D_WLD_USABLE` dice qué
  haría la E, para mostrar el aviso («E: abrir la puerta», «E: llamar al ascensor»…). La demo y el *Jugar* del editor
  traen la botonera (visor con la planta y la flecha, un botón por planta que se enciende en ámbar, teclas 0-9) y
  los avisos.
- **Editor:**
  - En el panel del sector: *Movimiento* (Quieto, Puerta, Plataforma, Cabina, Corredera), *Hojas* (corredera),
    *Hasta*, *Velocidad*, *Espera*, *Automática* y *Gráfico de la puerta*.
  - Herramienta *Ascensor* (`g3d_wldedit_lift`): se arrastra el rectángulo de la cabina y, con R, se elige el
    lado de la puerta. Desde la capa actual hasta la última, en cada planta pone un anillo de muros de 20 cm por
    fuera con una puerta de rellano de 1 m. Abajo pone la cabina (2,5 m) y, en las plantas de encima, el hueco.
    Todo lleva una etiqueta nueva.
  - *Jugar* usa la E.
  - Órdenes de guion: `prop x z mov|hojas|hasta|vel|espera|auto valor`, `puerta_grafico x z código`, `ascensor x0 z0 x1 z1 lado [etiqueta
    [capa_arriba]]` y `asc_graficos suelo techo paredes puertas`.
  - La comprobación de huecos entre capas no mira los sectores que se mueven.
- **Comprobación:** `DemoWLD/oficina5.wld` (fuentes en `oficina5_src/`). Es la oficina de tres plantas con:
  - todas las puertas de sala como puertas, la de la entrada automática;
  - un ascensor cerrado de la planta baja a la 2, en la oficina del este;
  - una plataforma automática en la plaza que sube a un escenario.

  Tiene 0 problemas. En juego (BennuGD3, Vulkan), el personaje llama al ascensor, entra, sube a la planta 1 montado
  en la cabina y sale.

Limitaciones:
- Dos móviles pegados comparten la pared de entre ellos, y la rehace solo el primero.
- Las cajas de colisión de las paredes de la cabina solo valen para paredes alineadas con x o z.
- Las puertas son cajas (AABB).
- No hay sonido todavía.

### 6.7 Estado (fase 6a, objetos, 2026-12-28)

- **Formato:** bloque `OBJS` por capa (sección 8). Cada objeto tiene tipo, posición (x, z y altura sobre el suelo
  que tiene debajo), giro, cabeceo y alabeo, escala o tamaño, color, dos valores que dependen del tipo, etiqueta,
  indicadores, nombre[32] y ruta[128]. Todo a 0 = su valor de siempre.
- **Tipos:**
  - *Modelo*: un `.glb`, `.gltf`, `.obj` o `.fbx` con ruta relativa al mapa. Con *Sólido*, una caja a su alrededor
    que no se atraviesa.
  - *Luz*: puntual o *Foco*, con *Sombras* opcionales.
  - *Fuego*: el de `G3D_FIRE_ADD`, con llamas, luz, humo y brasas.
  - *Humo*: una columna del humo iluminado de `G3D_FX`.
  - *Zona*: una caja invisible girada; el juego pregunta en cuál está.
- **Motor** (`libmod_3d_wldobj.c`):
  - `G3D_WLD_OBJECTS(escena)` los pone y `G3D_WLD_OBJECTS_CLEAR` los quita. Cada archivo de modelo se carga una vez.
    El fuego y el humo cuelgan de una entidad vacía de la escena, así que se van con ella.
  - Para el juego: `G3D_WLD_OBJECT_COUNT`, `_FIND`, `_KIND`, `_TAG`, `_NAME`, `_X`, `_Y`, `_Z` y `_HANDLE` (la
    entidad o la luz en que se convirtió), y `G3D_WLD_ZONE_AT`.
- **Editor:** herramienta *Objeto* (DECORAR). Pone el tipo elegido en Propiedades; se elige y arrastra con
  *Seleccionar* y Supr lo quita. En planta, cada uno es un cuadrado con su letra (M, L, F, H, Z), su nombre, hacia
  dónde mira y, si es una zona, su caja. El panel muestra los campos de su tipo y un desplegable con los modelos que
  hay junto al mapa. La vista 3D los enseña y *Jugar* los pone (y escribe arriba el nombre de la zona).
  Orden de guion: `objeto tipo x z [campo valor]...`. Tipos: modelo, luz, fuego, humo, zona. Campos: nombre, ruta,
  tag, y, giro, cabeceo, alabeo, escala, ancho, alto, fondo, color r g b, intensidad, alcance, tam, cantidad,
  solido, sombra, foco.
  Al copiar una capa se copian sus objetos.
- **Comprobación:** `DemoWLD/oficina6.wld` (fuentes en `oficina6_src/`; `muebles.py` hace los muebles en `.glb`).
  Es la oficina de la fase 5 amueblada, con 89 objetos y 0 problemas:
  - mostrador con un foco encima, plantas;
  - mesas de reuniones con sillas, puestos con pantalla;
  - siete racks sólidos y la luz azul de la sala de servidores;
  - una hoguera en la plaza y humo en la azotea;
  - tres zonas con nombre.

  En juego (BennuGD3, Vulkan) se ve todo y el letrero dice la zona.
- **Trampa:** el motor convierte en bombilla toda pieza con emisivo de 0,8 o más (`G3D_AUTO_LIGHTS`). Cientos de
  LED y pantallas así quemaban la imagen en blanco. Los muebles usan menos de 0,8 para brillar sin alumbrar.

### 6.8 Estado (fase 6b, puertas con bisagra y zonas que actúan, 2026-12-29)

- **Puerta** (tipo nuevo de objeto): un modelo que gira sobre una bisagra en su borde izquierdo, o en el derecho
  con *Bisagra a la derecha*.
  - `p0` son los grados que abre (0 = 90; negativo = hacia el otro lado) y `p1` los grados por segundo (0 = 120).
  - La hoja tiene caja de choque, y `G3D_WLD_USE` / `G3D_WLD_USABLE` la abren y la cierran como las puertas de
    sector. `G3D_WLD_MOVER_START` con su etiqueta también.
  - *Automática*: se abre sola cuando alguien se acerca a 1,4 m y se cierra a los 3 s.
  - Nunca se cierra sobre un personaje: si al cerrar lo tocaría, vuelve a abrirse; si al abrir, espera.
  - Si la puerta tiene etiqueta y una puerta de sector cercana también, gana la más cercana; dentro de una cabina,
    la cabina.
- **Zonas que actúan** al entrar un personaje (campo `action`, sin que el juego haga nada):
  - *Activar* (`G3D_WLD_ZONE_START`): pone en marcha lo que se mueve con la etiqueta `target`.
  - *Teletransportar* (`G3D_WLD_ZONE_TELEPORT`): lleva al personaje a la bandera número `target`.
  - *Mensaje* (`G3D_WLD_ZONE_MESSAGE`): el motor no hace nada; el juego lee `G3D_WLD_OBJECT_TEXT`.
  - *Solo la primera vez* (indicador 32): actúa una vez.
  - Las zonas saben quién está dentro de cada una, así que actúan al entrar y no en cada fotograma.
- **Formato:** el registro `OBJS` crece a 308 bytes con acción, objetivo y texto[64]. Los mapas de la fase 6a
  (236 bytes) se siguen leyendo: cada lista guarda el tamaño de su registro y lo que falta queda a 0.
- **Editor:**
  - Tipo *Puerta (modelo con bisagra)*, con *Abre*, *Velocidad*, *Bisagra a la derecha* y *Automática*.
  - En la zona, el desplegable *Al entrar* con *Etiqueta*, *Bandera* o *Mensaje*, y *Solo la primera vez*.
  - En planta, la puerta se dibuja con su hoja y el arco por donde abre (letra P).
  - *Jugar* escribe el mensaje de la zona en el centro.
  - Guion: tipo `puerta`; campos `angulo`, `vel`, `bisagra_der`, `auto`, `una_vez`,
    `accion nada|activar|mensaje|teleporte`, `objetivo`, `texto` (`_` = espacio).
- **Comprobación:**
  - `tests/test_wld_layers.c` prueba lo siguiente:
    - la puerta abre a 90° en 1 s y la bisagra queda fija;
    - no cierra con alguien en el hueco;
    - una zona teletransporta a su bandera;
    - otra activa su etiqueta una sola vez.
  - En `oficina6.wld`:
    - una puerta de madera en la cocina;
    - una zona con mensaje ante la sala de servidores;
    - una zona que abre la corredera de reuniones;
    - un portal en la azotea que baja a la calle.

    Se ve y funciona en BennuGD3 (Vulkan).

### 6.9 Estado (fase 6c, líquidos y sonido, 2026-12-29)

- **Líquidos** (por sector: `liquid` y `liquid_h`, la superficie sobre la elevación de la capa):
  - Tipos: agua, lava y ácido. Una piscina es un sector con el suelo más bajo que el de al lado y el líquido hasta
    cerca del borde.
  - Se dibujan con las zonas de fluido del motor, cada una con su estilo:
    - agua y ácido transparentes y con ondas;
    - lava opaca y brillante, con luces naranjas por encima cada 4 m.
  - Las zonas de fluido ahora tienen tipo y dueño propios, así que el mapa quita solo las suyas
    (`g3d_fluid_clear_owner`). También se miran por sus triángulos (una piscina en L) y tienen fondo: bajo el suelo
    de la piscina no se «bucea».
  - Los personajes nadan solos (`G3D_CHAR_SET_WATER`) en agua y ácido que los cubre hasta el pecho. Salen nadando
    hasta unos escalones o saltando (en el agua, el salto es una brazada hacia arriba).
  - Un sector que se mueve no lleva líquido.
  - El juego pregunta `G3D_WLD_LIQUID_AT` para hacer daño en la lava o el ácido.
- **Sonido** (objeto *Sonido*: un `.wav` o `.ogg` junto al mapa). El motor no tiene audio: calcula y el juego toca
  con `libmod_sound`.
  - `G3D_WLD_SOUND_GAIN` combina el volumen, la distancia (nada más allá de su radio, 15 m por defecto) y lo que hay
    en medio:
    - cada pared o puerta cerrada deja pasar el 45 %;
    - el cristal, el 60 %;
    - cada planta de diferencia, el 30 %.
  - `_PAN` da la posición respecto a la cámara; el renderizador fija la escucha en cada fotograma.
  - Con *En bucle* suena siempre (etiqueta 0) o mientras se mueve lo que tiene su etiqueta (`_ACTIVE`).
  - Sin bucle, suena una vez cada vez que empieza a moverse algo con su etiqueta o una zona la activa
    (`G3D_WLD_SOUND_NEXT`), o cuando el juego la pide (`_PLAY`).
  - `G3D_WLD_OBJECT_PATH` da la ruta del archivo junto al mapa.
- **Formato:** `SECT` pasa a 52 bytes (líquido y superficie). Los mapas anteriores se leen igual.
- **Editor:**
  - En el panel del sector, *Líquido* y *Superficie*. En planta, el sector toma el color de su líquido.
  - El tipo de objeto *Sonido*, con un desplegable de los `.wav` y `.ogg` junto al mapa, *Se oye hasta*, *Volumen* y
    *En bucle*. En planta lleva la letra S y el círculo de hasta dónde se oye.
  - Guion:
    - sector: `prop x z liquido agua|lava|acido` y `prop x z nivel 0.8`;
    - objeto: tipo `sonido` con los campos `radio`, `volumen` y `bucle`.
  - *Jugar*:
    - toca los sonidos (procesos `sonidos` y `sonido_ajusta`), avisa en la lava o el ácido y da brazadas;
    - el mapa temporal lleva la ruta entera de modelos y sonidos. Antes los modelos no cargaban en *Jugar*, porque
      buscaban junto al mapa temporal.
- **Comprobación:**
  - `tests/test_wld_layers.c` prueba lo siguiente:
    - el líquido pasa por el archivo;
    - `liquid_at` dentro, encima y al lado;
    - un personaje en el agua flota hasta la superficie y deja de nadar al salir;
    - el volumen y la panorámica;
    - dos paredes dejan 0,45²;
    - el sonido único al moverse la puerta de su etiqueta y el bucle mientras se mueve.
  - En `oficina6.wld` hay una piscina de 2 m con escalones y un foso de lava en la plaza, y ocho sonidos
    (`oficina6_src/sonidos.py` los sintetiza en `sonidos/`):
    - servidores, fuente, hoguera y lava;
    - la puerta de la cocina y la corredera;
    - el motor y la campana del ascensor.

    En BennuGD3 (Vulkan) se ve el agua (también desde dentro) y la lava, y los volúmenes cambian como deben.

### 6.10 Mapas de Doom (importador de WAD, 2026-12-29)

- `G3D_LOAD_WAD(iwad, pwad, mapa)` carga un mapa de Doom o Doom II (y de un añadido) como un `.wld` con capas en
  memoria, y `G3D_WAD_CONVERT` lo guarda en disco con sus gráficos en PNG (`<destino>_tex/`) para abrirlo en el
  editor. El núcleo está en `libmod_3d_wad.c`, sin bibliotecas: lee el WAD, compone las texturas (con sus agujeros)
  y escribe PNG sin comprimir.
- **Qué pasa a qué** (1 unidad = 1/32 m; el plano se refleja en x para que no se vea espejado):
  - sector → sector de la única capa, con su luz (`bright`) y cielo abierto donde el techo es `F_SKY`;
  - suelos de agua, nukage, slime y lava → el líquido correspondiente, con el suelo 0,3 m más bajo;
  - línea → pared con los gráficos de su lado derecho y, si los tiene, los del izquierdo (`btop/bmid/bbot`), con
    los anclajes de Doom (superior colgado del techo bajo salvo *upper unpegged*; *lower unpegged*);
  - una textura central entre dos sectores es una reja que se dibuja una vez (`PANE_ONCE`);
  - puertas manuales → el sector de detrás es una puerta; puertas, ascensores y suelos por etiqueta → sectores que
    se mueven, activados por interruptores (paredes `SWITCH`, `ONCE` para S1) o por zonas a lo largo de las
    líneas que se pisan;
  - teletransportes → zonas hacia las banderas 1000+; salidas → zonas con el nombre `salida`;
  - cosas: salidas de jugador (banderas 1-4 y 0), deathmatch (11+), lámparas, velas y antorchas (luces y fuegos).
    Monstruos y objetos se quedan fuera.
- **Motor:** `G3D_WLD_USE` pulsa interruptores (`G3D_WLD_USABLE_SWITCH`); cada pared puede tener los gráficos de su
  otra cara; la luz de cada sala sale de su `bright`; el cielo puede ser una imagen del mapa (`TEXS`).
- **Formato:** `SECT` pasa a 56 bytes (`bright`) y `WALL` a 64 (gráficos y desplazamiento de la otra cara). Los
  mapas anteriores se leen igual.
- **Editor:** *Abrir* acepta también `.wad`. Se elige el mapa y, si es un añadido, el WAD del juego (de los de la
  misma carpeta; según sus mapas, Doom o Doom II). Se convierte en `<wad>_<mapa>.wld` junto al WAD, con sus gráficos
  en `<wad>_<mapa>_tex/`, y se abre como cualquier mapa. Guion: `abrir_wad iwad pwad|- mapa`.
  *Jugar* ya no exige un FPG: sin él, el juego usa solo las texturas del propio mapa (sus PNG) y solo avisa si
  alguna superficie usa un gráfico que el mapa no trae.
- **Demo:** `demo_wld.prg` acepta `doom2.wad [añadido.wad] [MAP01]` (el tipo de cada argumento sale de su
  extensión); con un WAD pone ambiente oscuro, escalones de 0,76 m y ojos a 1,28 m.
- **Comprobación:**
  - `tests/test_wad.c` crea un WAD pequeño y comprueba alturas, puertas, líquido, banderas, zonas, texturas con
    agujeros y el PNG exportado;
  - con `G3D_TEST_WAD=doom2.wad` convierte y construye todos sus mapas: los 32 de Doom II, los 27 de doom.wad y los
    de ACHERON, CRAP115 y FAVA (estos con doom.wad: ninguna textura perdida).
  - En BennuGD3 se ven bien MAP01 de Doom II y E1M1 de FAVA.
  - Los WAD comerciales y lo que se extrae de ellos no se suben a ningún repositorio.

### 6.11 Estado (fase 7, rampas, y lo de Doom en el editor, 2026-12-29)

- **Rampas** (por sector: `slope`, `slope_dir`, `floor_to`, `ceil_to`):
  - El suelo y/o el techo pasan a ser un plano. En el extremo de atrás del sector (según `slope_dir`, en grados:
    0 = +z, 90 = +x) están a `floor_h` / `ceil_h`, y en el de delante a `floor_to` / `ceil_to`.
  - No se guarda ninguna pared ni ningún punto de referencia: el plano se calcula con los puntos del sector, así que
    editar el sector no rompe nada.
  - Cada pared toma las alturas en sus dos extremos. Donde una rampa cruza el suelo de al lado, el escalón cambia de
    lado a mitad de pared y se dibuja solo la parte que toca (un triángulo). Las texturas siguen la pendiente.
  - Las consultas (`G3D_WLD_FLOOR_AT`, `_CEIL_AT`, `_HEIGHTS`, banderas y objetos sobre el suelo) dan la altura en
    el punto. La colisión sale sola de la malla.
  - Un sector que se mueve no lleva rampa.
  - Partir un sector con rampa deja la rampa en cada mitad, cada una de punta a punta: hay que ajustarlas.
- **Editor, panel del sector:**
  - *Rampa* (plano, suelo, techo o los dos), *Hacia* (grados, con botones +z +x -z -x), *Suelo al final* y
    *Techo al final*.
  - *Ajustar a los vecinos*: el suelo de atrás a la altura del sector que toca ese extremo y el de delante a la del
    otro, para unirlos sin escalón.
  - En la planta, una flecha amarilla indica hacia dónde sube.
  - *Luz de la sala* (`bright`).
- **Editor, panel de la pared:**
  - *Interruptor* y *Solo una vez* (pone en marcha su etiqueta).
  - *La otra cara*: los gráficos y el desplazamiento vistos desde el sector de detrás.
  - *Cómo se colocan los gráficos*: los anclajes de Doom (arriba colgado del techo bajo, abajo alineado con el techo,
    central apoyado en el suelo, panel una sola vez).
- **Guion:**
  - `prop x z rampa grados suelo_al_final [techo_al_final]`, `prop x z rampa no`, `prop x z rampa_ajustar`,
    `prop x z luz 0.5`;
  - `pared x z interruptor etiqueta [una]`, `pared x z tag n`, `pared x z central|arriba|abajo|bcentral|barriba|babajo codigo`.
- **Formato:** `SECT` pasa a 72 bytes. Los mapas anteriores se leen igual.
- **Comprobación:**
  - `tests/test_wld_layers.c` (bloque *ramps*): sin escalón en los extremos, la pendiente y la normal del suelo, el
    escalón lateral que cambia de lado a mitad, las consultas con altura, la dirección contraria y que un sector que
    se mueve se queda plano. `test_wld_format` guarda y lee la rampa.
  - `oficina7.wld` (`oficina7_src/oficina7.py`) añade a oficina6, en la plaza:
    - una rampa hasta una terraza cubierta a 1,5 m, con el techo en pendiente y poca luz;
    - una puerta arriba que abre un interruptor en un pilar al pie de la rampa;
    - la sala de servidores más oscura.

    En BennuGD3 el personaje sube la rampa (a mitad está a 0,9 m, en el suelo), el interruptor abre la puerta y la
    pared lateral de la rampa es el triángulo justo.

### 6.12 Mapas de Duke Nukem 3D (importador de Build, 2026-12-29)

- **Lector** (`libmod_3d_build.c/.h`): el GRP del juego (`DUKE3D.GRP`), o una carpeta con sus ficheros sueltos
  (`TILES*.ART`, `PALETTE.DAT`, y si hay, un GRP; los sueltos mandan), o un `.MAP` suelto (los gráficos en su
  carpeta). Mapas de las versiones 7, 8 y 9. Los gráficos se leen del ART: rutas `art:N`; el color 255 es
  transparente.
- **Escala:** 1/320 m por unidad en planta y 16 veces más fina en altura: una sala de 16384 mide 3,2 m. El plano
  se gira media vuelta (`-x`, `-y`), sin espejo. Un téxel = 16 unidades = 0,05 m, el tamaño de los suelos.
- **Paredes:** una por cada par de caras. Cada cara lleva sus gráficos, su desplazamiento y su estiramiento.
  - Build estira cada pared a su manera (xrepeat, yrepeat). Por eso el formato gana `scale_x`/`scale_y` por cara:
    `WALL` pasa a 80 bytes; 0 = 1, así que los mapas anteriores se ven igual.
  - La parte de abajo usa la otra cara si lleva el bit 2.
  - Los anclajes salen de la cara que ve cada parte: el bit 4 ancla arriba al techo propio y abajo al techo.
  - Las paredes enmascaradas (bit 16) son paneles.
- **Sectores:**
  - Las pendientes de Build son rampas: los dos planos giran sobre la primera pared, así que van en la misma
    dirección.
  - Un techo paralaje queda abierto al cielo; el más usado es el cielo del mapa.
  - El sombreado da la luz de la sala.
  - Lotags: 20 y 22, puertas de techo (se abren hasta el techo vecino más cercano); 9, 25 y 26, correderas; 16-19,
    plataformas y ascensores (se ponen en marcha al pisarlos); 1, agua poco profunda; 2, bajo el agua; 32767,
    zona `secreto`; 65535, zona `salida`.
- **Canales:**
  - Un interruptor es una pared, o un sprite en una pared, con un gráfico de interruptor y un lotag. Pone en marcha
    los sectores que tienen un activador con ese lotag (su etiqueta).
  - Una placa de presión es una zona START.
  - El botón nuclear es una zona `salida`.
- **Sectores que se solapan:** Build permite sectores encima de otros en planta, por ejemplo un conducto sobre una
  sala.
  - Cada sector va, del suelo más bajo al más alto, a la primera capa donde no pisa a nadie.
  - Un vecino de otra capa se copia en la capa, si cabe y no se mueve, para que el paso quede abierto.
  - Una pared hacia un sector que no está en la capa es invisible.
  - E1L1 sale con varias capas; los avisos de cruces que quedan son toques en T entre salas pegadas, normales en
    Build.
- **Salidas:** las banderas 0 y 1 son el inicio del mapa; de la 11 en adelante, las de multijugador.
- **Se quedan fuera** los sprites de decoración, los actores y los efectores de sector, salvo lo de las puertas.
- **BennuGD:** `G3D_LOAD_BUILD(datos, mapa)`, `G3D_BUILD_MAP_COUNT/NAME`, `G3D_BUILD_CONVERT(datos, mapa, destino)`.
- **Editor:** *Abrir* acepta `.map` (se convierte directamente) y `.grp` (se elige el mapa en una ventana). Se
  guarda junto al fichero como `.wld`, con los gráficos en `<nombre>_tex/tileNNNN.png`. Guion:
  `abrir_build grp|map mapa`.
- **Comprobación:**
  - `tests/test_build.c` hace un GRP con paleta, tiles y un mapa (puerta de techo cerrada, suelo en pendiente, cielo
    paralaje, interruptor y activador) y comprueba:
    - la conversión, las alturas y la pendiente consultada;
    - el estiramiento, los anclajes y el interruptor;
    - el PNG y la lectura del `.wld` exportado.
  - Con `G3D_TEST_BUILD=<grp o carpeta>` convierte todos los mapas del juego. E1L1-E1L6 dan 0 gráficos perdidos.
  - En BennuGD3 se ven la azotea de E1L1 con el horizonte y el vestíbulo del cine (moqueta, piedra con las
    molduras en su sitio, taquilla, puertas del ascensor).

## 7. Herramientas compuestas

Para que no haya que construir a mano lo que tiene varias piezas:

| Herramienta | Qué hace |
|---|---|
| **Escalera** | se dibuja el rectángulo y la dirección de subida; crea N sectores escalón (alto ≤ 0,5 m, lo que sube el personaje) hasta el suelo de la capa de arriba y abre el hueco encima |
| **Hueco** | se dibuja un polígono que atraviesa dos capas: quita ese trozo de la de arriba y pone `sin_techo` abajo |
| **Puerta** | se dibuja la puerta en una pared: crea el sector fino de puerta, sus dinteles y su movimiento |
| **Ascensor** | se dibuja la cabina: crea las paredes del hueco en las plantas que atraviesa, la puerta de cada rellano, la cabina y su recorrido (hecho, fase 5) |
| **Cristal** | se elige una pared entre dos sectores: le pone textura central y material transparente |

## 8. Formato de archivo (implementado en la fase 1)

La especificación exacta está al principio de `libmod_3d/src/libmod_3d_wldmap.c`; aquí, lo esencial.

**Misma extensión, otra cabecera:**
- DIV: `wld\x1a\x0d\x0a\x01\x00`.
- Nuevo: `wld\x1a\x0d\x0a\x02\x00`. El cargador elige por ese byte, y DIV rechaza el nuevo en lugar de
  leerlo mal.

**Por bloques:** 4 letras, tamaño de 32 bits y los datos. El lector salta los bloques que no conoce.

**Listas con tamaño de registro:** cada lista guarda cuántos registros tiene y cuánto ocupa cada uno. El lector
toma del principio de cada registro los campos que conoce y salta el resto; los campos que le faltan a un registro
corto valen 0. Por eso **los campos nuevos solo se añaden al final de un registro, y 0 debe significar «como
antes»**. Así un mapa nuevo abre en un motor más viejo y uno viejo en un motor nuevo.

| Bloque | Contenido |
|---|---|
| `INFO` | 1 registro: texel (metros por texel), cielo, título[32], FPG[128] (ruta relativa al mapa si se puede; vacía en los mapas de antes) |
| `CAPA` | una por capa, hecha a su vez de bloques: |
| `  HEAD` | 1 registro: nombre[32], elevación |
| `  VERT` | x, z en `double` (metros) |
| `  SECT` | suelo, techo (`float`, sobre la elevación), textura de suelo y de techo, etiqueta, losa y su textura (fase 2), movimiento, hasta, velocidad y espera (fase 5), líquido y su superficie (fase 6c), luz (Doom), rampa: tipo, dirección, suelo y techo al final (fase 7; 72 bytes) |
| `  WALL` | v0, v1, delante, detrás, texturas superior, central e inferior, desplazamiento x e y (`float`), etiqueta, indicadores (1 = panel; fase 4), gráficos superior, central e inferior y desplazamiento de la otra cara (Doom; 64 bytes), estiramiento x e y de cada cara (`scale_x`, `scale_y`, `bscale_x`, `bscale_y`; 0 = 1; Build; 80 bytes) |
| `  FLAG` | x, z en `double`, número |
| `  OBJS` | (fase 6; solo si hay) tipo, x, z en `double`, altura, giro, cabeceo, alabeo, escala x y z, r g b, p0, p1, etiqueta, indicadores, nombre[32], ruta[128], acción, objetivo, texto[64] (308 bytes; 6b) |
| `TEXS` | (fase 4; solo si hay) código, tipo (0 gráfico, 1 imagen, 2 animada), primero, cuántos, fps, opacidad, ruta[128] |

Little endian; `float` y `double` IEEE. Las coordenadas van en `double` para que convertir un mapa de DIV no pierda
nada: el convertido construye exactamente lo mismo que el original.

Bloque previsto para fases siguientes: `MATS` (materiales). Los objetos del motor van en `OBJS` (fase 6). Los
sectores móviles no necesitaron bloque propio: van en `SECT`.

**Lectura segura:** un archivo cortado, con listas que dicen tener más de lo que caben o con números no finitos se
rechaza sin colgarse ni salirse de la memoria (probado con miles de archivos dañados bajo AddressSanitizer). El
guardado escribe a un archivo temporal y lo renombra.

## 9. Construcción en el motor

1. **Leer** cualquiera de los dos formatos a la misma estructura en memoria (mapa con capas).
2. **Por capa**, el algoritmo de hoy: grafo plano → caras → suelos, techos y paredes.
3. **Entre capas:** losas con canto y cara inferior, recorte de techos que chocan con losas, huecos.
4. **Sectores móviles** fuera de la malla estática: cada uno en su entidad y su cuerpo cinemático.
5. **Mallas por capa y por material**, para que el motor descarte por visibilidad lo que no se ve
   (una planta entera cuando estás en otra).
6. Colisión, luces automáticas y objetos, como ahora.

## 10. Fases

Cada fase termina con algo que se puede comprobar:

| Fase | Contenido | Comprobación |
|---|---|---|
| 0 | separar el cargador en *leer → mapa en memoria → construir* | los mapas de DIV salen idénticos (comparar capturas con las de ahora) |
| 1 | formato nuevo: leer, guardar y convertir desde DIV, en el núcleo C | DIV → nuevo → construir da lo mismo; leer y guardar da el mismo archivo |
| 2 | capas en la construcción: elevación, losas, huecos, comprobaciones, `*_AT` | casa de dos plantas hecha por código, recorrida en DemoWLD |
| 3 | editor3d modo planta: capas, dibujar, editar, texturas, vista 3D, deshacer, abrir DIV, guardar | dibujar la casa de la fase 2 en el editor y jugarla |
| 4 | escaleras, huecos, cristales, texturas animadas | edificio con escalera y ventanas |
| 5 | puertas y ascensores (cuerpos cinemáticos, personaje sobre plataformas) | puerta y ascensor entre plantas, en juego |
| 6 | objetos del motor dentro del mapa (modelos, luces, agua, fuego, zonas, reglas) | mapa con objetos y reglas cargado desde el juego |
| 7 | pendientes (rampas) — hecha 2026-12-29 | rampa hasta una terraza (oficina7) |

## 11. Decisiones (tomadas el 2026-12-28)

1. **Texturas:** las dos, FPG y PNG con materiales completos (normales, relieve).
2. **Puertas:** las dos, verticales estilo Doom y de modelo glTF; también correderas dentro de la pared (verticales y
   correderas hechas en la fase 5; las de modelo, con los objetos de la fase 6).
3. **Pendientes (rampas):** cuando hagan falta; no tienen fase fija.
4. **«Jugar» desde el editor:** con BennuGD2 y BennuGD3 si se puede; si no, BennuGD3.
