"""
Referencia en Python del cifrado AES-128 CTR y de las tramas binarias del
enlace LoRa (v4.7).

NO forma parte de la interfaz (la estación de tierra sigue igual: el
Arduino de tierra descifra, traduce y le pasa texto normal). Sirve para:

  - generar una clave nueva:           python cripto_referencia_v4_7.py generar
  - comprobar que Arduino y Python
    hacen la misma cuenta:             python cripto_referencia_v4_7.py prueba
  - descifrar y traducir una trama
    capturada (en hexadecimal, desde
    el SYNC hasta el checksum):        python cripto_referencia_v4_7.py descifrar <hex>
  - autocomprobación de este fichero:  python cripto_referencia_v4_7.py test

La clave y el IV se leen de claves_v4_7.h (el mismo fichero que usan los
Arduinos), así que no hay que copiarlos a mano.

Formato de una trama de radio (igual que cripto_v4_7.h y satelite_v4.7.ino):
    [SYNC] [LONGITUD] [contador 4, big-endian] [AES-CTR(datos + comprobación)] [CHECKSUM]
    SYNC = A5 (satélite) o 5A (tierra); LONGITUD = bytes entre ella y el CHECKSUM;
    comprobación = suma de n y de los datos sin cifrar, truncada a un byte
    (solo cuadra al descifrar con la clave buena);
    CHECKSUM = suma de LONGITUD, contador y lo cifrado, truncada a un byte.

Bloque contador (16 bytes):
    bytes  0-8   IV fijo
    byte   9     dirección: 1 = satélite->tierra, 2 = tierra->satélite
    bytes 10-13  contador de trama (32 bits, big-endian)
    bytes 14-15  contador de bloque (16 bits, big-endian), empieza en 0

Requiere:  pip install pycryptodome
"""

import base64
import os
import re
import secrets
import struct
import sys

try:
    from Crypto.Cipher import AES
except ImportError:
    raise SystemExit("Falta pycryptodome. Instálalo con:  pip install pycryptodome")


DIR_SAT_A_TIERRA = 1
DIR_TIERRA_A_SAT = 2
SYNC_SATELITE, SYNC_TIERRA = 0xA5, 0x5A
_AQUI = os.path.dirname(os.path.abspath(__file__))
FICHERO_CLAVES = os.path.join(_AQUI, "claves_v4_7.h")
if not os.path.exists(FICHERO_CLAVES):     # En el repo las claves están en la carpeta del satélite
    FICHERO_CLAVES = os.path.join(_AQUI, "..", "satelite_v4.7", "claves_v4_7.h")



# ==================================================================
#  CLAVES
# ==================================================================

def _bytes_del_array(texto, nombre):
    """Saca los 16 bytes de 'const uint8_t <nombre>[16] ... = { 0x.., ... };'.
    Parámetros: texto (str del .h), nombre (str). Resultado: bytes."""
    bloque = re.search(nombre + r"\s*\[16\][^{]*\{(.*?)\}", texto, re.S)
    if not bloque:
        raise ValueError(f"No encuentro {nombre} en claves_v4_7.h")
    valores = re.findall(r"0[xX]([0-9A-Fa-f]{2})", bloque.group(1))
    if len(valores) != 16:
        raise ValueError(f"{nombre} debe tener 16 bytes y tiene {len(valores)}")
    return bytes(int(v, 16) for v in valores)



def leer_claves(ruta=FICHERO_CLAVES):
    """Lee la clave y el IV de claves_v4_7.h. Resultado: (clave, iv) bytes."""
    with open(ruta, encoding="utf-8") as f:
        texto = f.read()
    return _bytes_del_array(texto, "CRIPTO_CLAVE"), _bytes_del_array(texto, "CRIPTO_IV")



# ==================================================================
#  CIFRADO
# ==================================================================

def bloque_contador(iv, direccion, contador):
    """Bloque contador inicial de una trama (16 bytes).
    Parámetros: iv (16 bytes; solo se usan los 9 primeros), direccion (1/2),
    contador (int 32 bits). Resultado: bytes."""
    return iv[:9] + bytes([direccion]) + struct.pack(">I", contador) + b"\x00\x00"



def _xor_ctr(clave, iv, direccion, contador, datos):
    """AES-CTR 'a mano': la máscara del bloque i es AES(bloque_contador con
    los 2 últimos bytes = i). Es lo mismo que hace CTR<AES128> en Arduino
    con setCounterSize(2). Resultado: bytes del mismo tamaño que 'datos'."""
    ecb = AES.new(clave, AES.MODE_ECB)
    base = bloque_contador(iv, direccion, contador)
    salida = bytearray()
    for i in range(0, len(datos), 16):
        mascara = ecb.encrypt(base[:14] + struct.pack(">H", (i // 16) & 0xFFFF))
        trozo = datos[i:i + 16]
        salida += bytes(a ^ b for a, b in zip(trozo, mascara))
    return bytes(salida)



def comprobacion(datos):
    """Byte de comprobación de los datos sin cifrar (igual que cripto_comprobacion).
    Parámetros: datos (bytes). Resultado: int de 0 a 255."""
    return (len(datos) + sum(datos)) % 256



def cifrar(clave, iv, direccion, contador, datos):
    """Contador + (datos + comprobación) cifrados: lo que va entre LONGITUD y
    CHECKSUM. Parámetros: clave, iv (bytes), direccion (1/2), contador (int),
    datos (bytes). Resultado: bytes."""
    claro = datos + bytes([comprobacion(datos)])
    return struct.pack(">I", contador) + _xor_ctr(clave, iv, direccion, contador, claro)



def descifrar(clave, iv, direccion, crudo):
    """Inverso de cifrar(). Resultado: (contador, datos bytes).
    Lanza ValueError si es demasiado corta o no cuadra la comprobación
    (clave distinta)."""
    if len(crudo) < 6:
        raise ValueError("Trama demasiado corta")
    contador = struct.unpack(">I", crudo[:4])[0]
    claro = _xor_ctr(clave, iv, direccion, contador, crudo[4:])
    if claro[-1] != comprobacion(claro[:-1]):
        raise ValueError("No cuadra la comprobación: ¿clave distinta?")
    return contador, claro[:-1]



def checksum(datos):
    """Checksum de las tramas: suma de longitud y datos, truncada a un byte.
    Parámetros: datos (bytes, sin la longitud). Resultado: int 0-255."""
    return (len(datos) + sum(datos)) % 256



def montar_trama(sync, contenido):
    """Trama completa de radio: SYNC, LONGITUD, contenido y CHECKSUM.
    Parámetros: sync (int), contenido (bytes: contador + datos cifrados).
    Resultado: bytes."""
    return bytes([sync, len(contenido)]) + contenido + bytes([checksum(contenido)])



def abrir_trama(trama):
    """Comprueba SYNC, longitud y checksum de una trama completa.
    Resultado: (sync, contenido bytes). Lanza ValueError si está mal."""
    if len(trama) < 4 or trama[1] != len(trama) - 3:
        raise ValueError("Longitud incorrecta")
    contenido = trama[2:-1]
    if checksum(contenido) != trama[-1]:
        raise ValueError("Checksum incorrecto")
    return trama[0], contenido



# ==================================================================
#  TRAMAS DEL SATÉLITE (mismo formato que satelite_v4.7.ino)
# ==================================================================

class LectorBits:
    """Lee bits sueltos de unos bytes, el más alto primero (como sacarBits)."""

    def __init__(self, datos):
        """Prepara la lectura desde el primer bit.
        Parámetros: datos (bytes). Resultado: ninguno."""
        self.datos, self.pos = datos, 0

    def bits(self, n, con_signo=False):
        """Lee los n bits siguientes.
        Parámetros: n (nº de bits), con_signo (bool: complemento a 2).
        Resultado: int. Lanza ValueError si la trama se acaba antes."""
        if self.pos + n > len(self.datos) * 8:
            raise ValueError("La trama se ha acabado antes de tiempo")
        v = 0
        for _ in range(n):
            v = (v << 1) | ((self.datos[self.pos >> 3] >> (7 - (self.pos & 7))) & 1)
            self.pos += 1
        if con_signo and v >> (n - 1):
            v -= 1 << n
        return v



def _distancia(v):
    """Convierte un valor de 9 bits en distancia (511 = sin eco, 510 = parado).
    Parámetros: v (int). Resultado: int (cm, -1 o -2)."""
    return {511: -1, 510: -2}.get(v, v)



def traducir_satelite(datos):
    """Traduce los datos (ya descifrados) de una trama del satélite a las
    mismas líneas de texto que el Arduino de tierra manda al PC.
    Parámetros: datos (bytes). Resultado: list de str."""
    b, lineas = LectorBits(datos), []
    b.bits(4)                                              # seq
    hay_th, hay_media, hay_pos, latido, hay_ack, hay_foto = (b.bits(1) for _ in range(6))
    if latido:
        fallo_th, fallo_dist, cam, oye = b.bits(1), b.bits(1), b.bits(2), b.bits(1)
    num_dist = b.bits(4)
    if hay_th:
        lineas.append(f"1:{b.bits(11, True) / 10:.1f}:{b.bits(10) / 10:.1f}")
    if hay_media:
        lineas.append(f"6:{b.bits(14, True) / 100:.2f}")
    if hay_pos:
        lineas.append("7:" + ":".join(str(b.bits(24, True)) for _ in range(3)))
    if latido:
        if fallo_th:
            lineas.append("3:")
        if fallo_dist:
            lineas.append("5:")
        lineas.append(f"4:{oye}:{0 if cam == 3 else cam}")
    if hay_ack:
        lineas.append(f"8:{b.bits(4)}:{b.bits(20, True)}")
    ang = 0
    for i in range(num_dist):
        modo = b.bits(2)
        if i == 0:
            ang = b.bits(8)
        else:
            dif = b.bits(6, True)
            ang = b.bits(8) if dif == -32 else ang + dif
        lineas.append(f"2:{_distancia(b.bits(9))}:{_distancia(b.bits(9))}:{ang}:{modo}")
    if hay_foto:
        tipo = b.bits(2)
        if tipo == 0:
            lineas.append(f"11:{b.bits(16)}:{b.bits(12)}")
        elif tipo == 1:
            n, lt = b.bits(12), b.bits(7)
            crudo = bytes(b.bits(8) for _ in range(lt))
            lineas.append(f"12:{n}:{base64.b64encode(crudo).decode()}")
        else:
            lineas.append(f"13:{b.bits(4)}")
    return lineas



def traducir_tierra(datos):
    """Traduce los datos de una respuesta de tierra. Resultado: list de str."""
    b = LectorBits(datos)
    seq, hay_cmd = b.bits(4), b.bits(1)
    linea = f"respuesta a la trama {seq}"
    if hay_cmd:
        linea += f", comando {b.bits(4)}:{b.bits(20, True)}"
    return [linea]



# ==================================================================
#  COMANDOS DE LÍNEA
# ==================================================================

# Los mismos datos y contadores que cripto_autotest() en el Arduino
CASOS_PRUEBA = [
    (DIR_SAT_A_TIERRA, 1, bytes(range(20))),
    (DIR_TIERRA_A_SAT, 70000, bytes(range(3))),
]



def comando_prueba():
    """Escribe el resultado de cifrar los CASOS_PRUEBA (comparar con cripto_autotest).
    Parámetros: ninguno. Resultado: ninguno."""
    clave, iv = leer_claves()
    for direccion, contador, datos in CASOS_PRUEBA:
        crudo = cifrar(clave, iv, direccion, contador, datos)
        print(f"AUTOTEST dir={direccion} ctr={contador} -> {crudo.hex().upper()}")



def comando_generar():
    """Genera y escribe una clave y un IV nuevos, listos para claves_v4_7.h.
    Parámetros: ninguno. Resultado: ninguno."""
    nueva = secrets.token_bytes(16)
    iv = secrets.token_bytes(9) + bytes(7)
    formato = lambda b: ", ".join(f"0x{x:02X}" for x in b)
    print("// Pega esto en claves_v4_7.h (y deja el MISMO fichero en satelite y tierra)\n")
    print("const uint8_t CRIPTO_CLAVE[16] PROGMEM = {\n  " + formato(nueva) + "\n};\n")
    print("const uint8_t CRIPTO_IV[16] PROGMEM = {\n  " + formato(iv) + "\n};")



def comando_descifrar(texto_hex):
    """Abre, descifra y traduce una trama capturada, y escribe sus líneas.
    Parámetros: texto_hex (str, desde el SYNC hasta el checksum). Resultado: ninguno."""
    clave, iv = leer_claves()
    sync, contenido = abrir_trama(bytes.fromhex(texto_hex.replace(" ", "")))
    direccion = DIR_SAT_A_TIERRA if sync == SYNC_SATELITE else DIR_TIERRA_A_SAT
    contador, datos = descifrar(clave, iv, direccion, contenido)
    print(f"{'satélite' if sync == SYNC_SATELITE else 'tierra'}, contador = {contador}")
    for linea in (traducir_satelite if sync == SYNC_SATELITE else traducir_tierra)(datos):
        print("  " + linea)



def comando_test():
    """Comprueba este fichero contra el modo CTR estándar de pycryptodome.
    Parámetros: ninguno. Resultado: ninguno (lanza AssertionError si algo no cuadra)."""
    clave, iv = leer_claves()
    for direccion, contador, datos in CASOS_PRUEBA + [
            (DIR_SAT_A_TIERRA, 123456, bytes(range(200)))]:        # 13 bloques
        propio = cifrar(clave, iv, direccion, contador, datos)
        inicial = int.from_bytes(bloque_contador(iv, direccion, contador), "big")
        estandar = AES.new(clave, AES.MODE_CTR, nonce=b"", initial_value=inicial)
        claro = datos + bytes([comprobacion(datos)])
        assert propio == struct.pack(">I", contador) + estandar.encrypt(claro), \
            "No coincide con AES.MODE_CTR de pycryptodome"
        assert descifrar(clave, iv, direccion, propio) == (contador, datos)
        assert abrir_trama(montar_trama(SYNC_SATELITE, propio)) == (SYNC_SATELITE, propio)
    print("OK: cifrado, descifrado y tramas coinciden con pycryptodome")



if __name__ == "__main__":
    orden = sys.argv[1] if len(sys.argv) > 1 else ""
    if orden == "generar":
        comando_generar()
    elif orden == "prueba":
        comando_prueba()
    elif orden == "descifrar" and len(sys.argv) >= 3:
        comando_descifrar("".join(sys.argv[2:]))
    elif orden == "test":
        comando_test()
    else:
        print(__doc__)
