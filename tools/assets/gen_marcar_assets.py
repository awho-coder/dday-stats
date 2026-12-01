#!/usr/bin/env python3
"""Genera los archivos de las marcas del comando "marcar" (p_marcar.c):

  models/marcar/simbolo/tris.md2  el simbolo, un cartel plano (plano YZ, de frente a +x: el juego lo gira hacia
                                  cada jugador): flecha amarilla hacia abajo (lugar, la punta en el origen) o "!"
                                  rojo (enemigo), con borde negro
  models/marcar/{centenas,decenas,unidades}/tris.md2
                                  un caracter de los metros (digito blanco sobre placa negra), sobre el simbolo;
                                  las unidades llevan la "m"
  models/marcar/skin.pcx          la textura de los dos: cuatro cuadros de color liso (negro, blanco, amarillo, rojo)
  sound/marcar/lugar.wav          aviso de una marca de lugar (dos notas suaves)
  sound/marcar/enemigo.wav        aviso de una marca de enemigo (tres notas rapidas, mas agudas)
  models/marcar/cruz/tris.md2     la cruz sobre un companero herido, para los Medics (p_marcar.c, medic_marca):
                                  cruz roja sobre placa blanca, o al reves cuando pide medico (pulsa)
  sound/marcar/medico.wav         aviso a los Medics de que un companero pide medico

Los caracteres son poligonos (pixeles de una letra de 3x5) de color liso: no hace falta transparencia, que los
modelos no tienen en todos los clientes. El juego los dibuja con RF_DEPTHHACK, por encima de las paredes.

Cuadros (deben coincidir con p_marcar.c):
  simbolo: 0 = vacio (lo que ven las demos MVD); 1 + tipo * ESCALAS + escala   (tipo 0 lugar, 1 enemigo)
  cruz:    0 = vacio; 1 + estilo * ESCALAS + escala   (estilo 0 normal, 1 pide medico: colores al reves y un
           poco mas grande; el juego alterna los dos para que pulse)
  numeros: 0 = vacio; 1 + escala * 10 + digito
  escala e: unidad de dibujo U0 * PASO^e (el juego elige la escala con la distancia y el zoom de quien mira, para
  que se vea siempre del mismo tamano en la pantalla)

Uso: gen_marcar_assets.py <paleta> <carpeta de salida>
  <paleta> es la de pics/colormap.pcx (sus ultimos 768 bytes) o un .bin de 768 bytes.
Solo usa la biblioteca estandar de Python.
"""
import math
import os
import struct
import sys
import wave

ESCALAS = 46        # MARCAR_SCALES en p_marcar.c
U0 = 0.05           # MARCAR_U0: unidad de dibujo (unidades del juego) de la escala 0; el simbolo mide 7 unidades de dibujo
PASO = 1.15         # MARCAR_STEP
DELTA = 0.3         # cuanto se adelanta (hacia quien mira) lo de color sobre lo negro, en unidades de dibujo

SKIN = "models/marcar/skin.pcx"
TEX = 16
# centro de cada cuadro de color de la textura (s, t)
UV = {"negro": (4, 4), "blanco": (12, 4), "amarillo": (4, 12), "rojo": (12, 12)}
RGB = {"negro": (0, 0, 0), "blanco": (255, 255, 255), "amarillo": (255, 205, 0), "rojo": (255, 30, 20)}

# letra de 3x5 (fila 0 arriba)
DIGITOS = {
    0: ("111", "101", "101", "101", "111"),
    1: ("010", "110", "010", "010", "111"),
    2: ("111", "001", "111", "100", "111"),
    3: ("111", "001", "111", "001", "111"),
    4: ("101", "101", "111", "001", "001"),
    5: ("111", "100", "111", "001", "111"),
    6: ("111", "100", "111", "101", "111"),
    7: ("111", "001", "001", "001", "001"),
    8: ("111", "101", "111", "101", "111"),
    9: ("111", "101", "111", "001", "111"),
}
LETRA_M = ("00000", "00000", "11110", "10101", "10101")
NUM_Z0 = 8.5        # el numero va arriba del simbolo: su borde de abajo, en unidades de dibujo
NUM_COLS = 17       # "999" + espacio + "m": 3 + 1 + 3 + 1 + 3 + 1 + 5
NUM_CENTRO = NUM_COLS / 2.0


def nearest(pal, rgb):
    best, bi = None, 0
    for i in range(255):    # el 255 queda para lo transparente
        r, g, b = pal[i * 3:i * 3 + 3]
        d = (r - rgb[0]) ** 2 + (g - rgb[1]) ** 2 + (b - rgb[2]) ** 2
        if best is None or d < best:
            best, bi = d, i
    return bi


def write_skin(path, pal):
    idx = {k: nearest(pal, v) for k, v in RGB.items()}
    rows = []
    for t in range(TEX):
        row = []
        for s in range(TEX):
            if t < 8:
                row.append(idx["negro"] if s < 8 else idx["blanco"])
            else:
                row.append(idx["amarillo"] if s < 8 else idx["rojo"])
        rows.append(row)
    head = struct.pack("<BBBBHHHHHH", 10, 5, 1, 8, 0, 0, TEX - 1, TEX - 1, 72, 72)
    head += bytes(48) + bytes((0, 1)) + struct.pack("<HH", TEX, 1) + bytes(58)
    body = bytearray()
    for line in rows:
        i = 0
        while i < TEX:
            v, run = line[i], 1
            while i + run < TEX and line[i + run] == v and run < 63:
                run += 1
            if run > 1 or v >= 0xc0:
                body += bytes((0xc0 | run, v))
            else:
                body.append(v)
            i += run
    open(path, "wb").write(head + bytes(body) + b"\x0c" + pal)


class Modelo:
    """Un md2 de caras planas: cada cara es un poligono convexo de un color, con vertices propios; cada cuadro da
    la posicion de todos los vertices (los que no se ven en ese cuadro quedan juntos en un punto)."""

    def __init__(self):
        # todos los colores, se usen o no: Q2PRO da por vacio un md2 con menos de 3 coordenadas de textura
        self.st_list = list(UV.values())
        self.st = {uv: i for i, uv in enumerate(self.st_list)}
        self.tris = []
        self.nverts = 0
        self.caras = []     # (primer vertice, cantidad)

    def cara(self, n, color):
        """Agrega una cara de n vertices (abanico) de un color; devuelve su numero."""
        si = self.st[UV[color]]
        v0 = self.nverts
        for k in range(1, n - 1):
            a, b, c = v0, v0 + k, v0 + k + 1
            self.tris.append(((a, b, c), (si, si, si)))
            self.tris.append(((a, c, b), (si, si, si)))     # de los dos lados
        self.caras.append((v0, n))
        self.nverts += n
        return len(self.caras) - 1

    def write(self, path, cuadros):
        """cuadros: lista de (nombre, {cara: [(x, y, z), ...]}); las caras que faltan quedan en un punto."""
        frames = b""
        for nombre, pos in cuadros:
            xyz = [None] * self.nverts
            for cara, pts in pos.items():
                v0, n = self.caras[cara]
                assert len(pts) == n
                for k in range(n):
                    xyz[v0 + k] = pts[k]
            punto = next((p for p in xyz if p is not None), (0.0, 0.0, 0.0))
            xyz = [p if p is not None else punto for p in xyz]
            lo = [min(p[k] for p in xyz) for k in range(3)]
            hi = [max(p[k] for p in xyz) for k in range(3)]
            scale = [max(hi[k] - lo[k], 0.001) / 255.0 for k in range(3)]
            frame = struct.pack("<3f3f16s", *scale, *lo, nombre.encode()[:15])
            for p in xyz:
                b = [min(255, max(0, int(round((p[k] - lo[k]) / scale[k])))) for k in range(3)]
                frame += struct.pack("<4B", *b, 0)
            frames += frame
        framesize = len(frames) // len(cuadros)

        glcmds = b""
        for vi, si in self.tris:
            glcmds += struct.pack("<i", 3)
            for k in range(3):
                s, t = self.st_list[si[k]]
                glcmds += struct.pack("<ffi", s / TEX, t / TEX, vi[k])
        glcmds += struct.pack("<i", 0)

        skins = [SKIN]
        ofs_skins = 68
        ofs_st = ofs_skins + 64 * len(skins)
        ofs_tris = ofs_st + 4 * len(self.st_list)
        ofs_frames = ofs_tris + 12 * len(self.tris)
        ofs_glcmds = ofs_frames + len(frames)
        ofs_end = ofs_glcmds + len(glcmds)
        head = struct.pack("<4s16i", b"IDP2", 8, TEX, TEX, framesize, len(skins), self.nverts, len(self.st_list),
                           len(self.tris), len(glcmds) // 4, len(cuadros), ofs_skins, ofs_st, ofs_tris, ofs_frames,
                           ofs_glcmds, ofs_end)
        data = head
        data += b"".join(s.encode().ljust(64, b"\0") for s in skins)
        data += b"".join(struct.pack("<hh", s, t) for s, t in self.st_list)
        data += b"".join(struct.pack("<6h", *vi, *si) for vi, si in self.tris)
        data += frames + glcmds
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, "wb").write(data)


def p(u, x, sx, z):
    """Punto del cartel: sx = hacia la derecha de quien mira (+y del modelo, que tiene +x hacia el), z arriba."""
    return (x * u, sx * u, z * u)


def rect(u, x, x0, x1, z0, z1):
    """Rectangulo en pantalla (x0..x1 a la derecha, z0..z1 arriba), en orden alrededor."""
    return [p(u, x, x0, z0), p(u, x, x1, z0), p(u, x, x1, z1), p(u, x, x0, z1)]


def escala(e):
    return U0 * PASO ** e


def write_simbolo(path):
    m = Modelo()
    tri_borde = m.cara(3, "negro")
    tri = m.cara(3, "amarillo")
    barra_borde = m.cara(4, "negro")
    punto_borde = m.cara(4, "negro")
    barra = m.cara(4, "rojo")
    punto = m.cara(4, "rojo")

    cuadros = [("vacio", {})]
    for tipo in range(2):
        for e in range(ESCALAS):
            u = escala(e)
            if tipo == 0:
                # flecha hacia abajo con la punta en el origen
                pos = {tri_borde: [p(u, 0, 0, -1.3), p(u, 0, 4.7, 6.7), p(u, 0, -4.7, 6.7)],
                       tri: [p(u, DELTA, 0, 0), p(u, DELTA, 3.5, 6), p(u, DELTA, -3.5, 6)]}
            else:
                # "!" con su borde; el punto abajo en el origen
                pos = {barra_borde: rect(u, 0, -1.7, 1.7, 1.9, 7.7),
                       punto_borde: rect(u, 0, -1.7, 1.7, -0.7, 2.5),
                       barra: rect(u, DELTA, -1, 1, 2.6, 7),
                       punto: rect(u, DELTA, -1, 1, 0, 1.8)}
            cuadros.append(("s%d_%d" % (tipo, e), pos))
    m.write(path, cuadros)
    return len(cuadros)


def write_cruz(path):
    m = Modelo()
    borde = m.cara(4, "negro")
    placa_b = m.cara(4, "blanco")
    vert_r = m.cara(4, "rojo")
    horiz_r = m.cara(4, "rojo")
    placa_r = m.cara(4, "rojo")
    vert_b = m.cara(4, "blanco")
    horiz_b = m.cara(4, "blanco")

    cuadros = [("vacio", {})]
    for estilo in range(2):
        for e in range(ESCALAS):
            u = escala(e)
            k = 1.15 if estilo else 1.0     # al pedir medico, un poco mas grande
            z0 = 3.5 - 3.5 * k              # crece desde el centro (3.5)

            def r(x0, x1, za, zb, x):
                return rect(u, x, x0 * k, x1 * k, z0 + za * k, z0 + zb * k)
            pos = {borde: r(-3.5, 3.5, 0, 7, 0)}
            placa, vert, horiz = (placa_r, vert_b, horiz_b) if estilo else (placa_b, vert_r, horiz_r)
            pos[placa] = r(-2.8, 2.8, 0.7, 6.3, DELTA)
            pos[vert] = r(-0.85, 0.85, 1.3, 5.7, 2 * DELTA)
            pos[horiz] = r(-2.2, 2.2, 2.65, 4.35, 2 * DELTA)
            cuadros.append(("c%d_%d" % (estilo, e), pos))
    m.write(path, cuadros)
    return len(cuadros)


def write_numero(path, lugar):
    """lugar 0 centenas, 1 decenas, 2 unidades (con la "m")."""
    m = Modelo()
    placa = m.cara(4, "negro")
    celdas = [[m.cara(4, "blanco") for _ in range(3)] for _ in range(5)]     # [fila][columna] del digito
    celdas_m = []
    if lugar == 2:
        celdas_m = [(f, c, m.cara(4, "blanco")) for f in range(5) for c in range(5) if LETRA_M[f][c] == "1"]

    def celda(u, col, fila):
        x0 = col - NUM_CENTRO
        z0 = NUM_Z0 + (4 - fila)
        return rect(u, DELTA, x0 - 0.02, x0 + 1.02, z0 - 0.02, z0 + 1.02)

    cuadros = [("vacio", {})]
    col0 = lugar * 4
    ancho = 4 if lugar < 2 else 10      # las unidades llevan la "m"
    for e in range(ESCALAS):
        u = escala(e)
        for d in range(10):
            pos = {placa: rect(u, 0, col0 - 0.5 - NUM_CENTRO, col0 - 0.5 + ancho - NUM_CENTRO,
                               NUM_Z0 - 0.6, NUM_Z0 + 5.6)}
            for f in range(5):
                for c in range(3):
                    if DIGITOS[d][f][c] == "1":
                        pos[celdas[f][c]] = celda(u, col0 + c, f)
            for f, c, cara in celdas_m:
                pos[cara] = celda(u, 12 + c, f)
            cuadros.append(("n%d_%d" % (e, d), pos))
    m.write(path, cuadros)
    return len(cuadros)


def tono(sr, notas, vol):
    """notas: (frecuencia, duracion, silencio despues); seno con un poco de 2do armonico y caida exponencial."""
    out = []
    for f, dur, gap in notas:
        n = int(sr * dur)
        for i in range(n):
            t = i / sr
            env = min(1.0, t / 0.004) * math.exp(-t * 7.0 / dur)
            s = math.sin(2 * math.pi * f * t) + 0.3 * math.sin(4 * math.pi * f * t)
            out.append(vol * env * s / 1.3)
        out += [0.0] * int(sr * gap)
    return out


def write_wav(path, samples, sr=22050):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(b"".join(struct.pack("<h", int(max(-1, min(1, s)) * 32000)) for s in samples))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    d = open(sys.argv[1], "rb").read()
    pal = d[-768:]
    out = sys.argv[2]
    os.makedirs(os.path.join(out, "models/marcar"), exist_ok=True)
    write_skin(os.path.join(out, SKIN), pal)
    n1 = write_simbolo(os.path.join(out, "models/marcar/simbolo/tris.md2"))
    write_cruz(os.path.join(out, "models/marcar/cruz/tris.md2"))
    for lugar, nombre in enumerate(("centenas", "decenas", "unidades")):
        n2 = write_numero(os.path.join(out, "models/marcar/%s/tris.md2" % nombre), lugar)
    sr = 22050
    write_wav(os.path.join(out, "sound/marcar/lugar.wav"), tono(sr, ((988, 0.09, 0.03), (1319, 0.16, 0.0)), 0.8), sr)
    write_wav(os.path.join(out, "sound/marcar/enemigo.wav"),
              tono(sr, ((1568, 0.07, 0.025), (1568, 0.07, 0.025), (2093, 0.14, 0.0)), 0.85), sr)
    write_wav(os.path.join(out, "sound/marcar/medico.wav"),
              tono(sr, ((659, 0.1, 0.04), (880, 0.1, 0.04), (1175, 0.2, 0.0)), 0.8), sr)
    print("simbolo: %d cuadros, numeros: %d cuadros cada uno" % (n1, n2))


if __name__ == "__main__":
    main()
