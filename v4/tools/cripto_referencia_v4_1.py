"""
Referencia en Python del cifrado AES-128 CTR del enlace LoRa (v4.1).

NO forma parte de la interfaz (la estación de tierra sigue igual: el
Arduino de tierra descifra y le pasa texto normal). Sirve para:

  - generar una clave nueva:           python cripto_referencia_v4_1.py generar
  - comprobar que Arduino y Python
    hacen la misma cuenta:             python cripto_referencia_v4_1.py prueba
  - descifrar una trama capturada
    (p. ej. con un receptor LoRa):     python cripto_referencia_v4_1.py descifrar <trama> [sat|tierra]
  - autocomprobación de este fichero:  python cripto_referencia_v4_1.py test

La clave y el IV se leen de claves_v4_1.h (el mismo fichero que usan los
Arduinos), así que no hay que copiarlos a mano.

Formato de una trama (igual que cripto_v4_1.h):
    BASE64( contador[4, big-endian] + AES-CTR(texto) )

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
_AQUI = os.path.dirname(os.path.abspath(__file__))
FICHERO_CLAVES = os.path.join(_AQUI, "claves_v4_1.h")
if not os.path.exists(FICHERO_CLAVES):     # En el repo las claves están en la carpeta del satélite
    FICHERO_CLAVES = os.path.join(_AQUI, "..", "satelite_v4.1", "claves_v4_1.h")



# ==================================================================
#  CLAVES
# ==================================================================

def _bytes_del_array(texto, nombre):
    """Saca los 16 bytes de 'const uint8_t <nombre>[16] ... = { 0x.., ... };'.
    Parámetros: texto (str del .h), nombre (str). Resultado: bytes."""
    bloque = re.search(nombre + r"\s*\[16\][^{]*\{(.*?)\}", texto, re.S)
    if not bloque:
        raise ValueError(f"No encuentro {nombre} en claves_v4_1.h")
    valores = re.findall(r"0[xX]([0-9A-Fa-f]{2})", bloque.group(1))
    if len(valores) != 16:
        raise ValueError(f"{nombre} debe tener 16 bytes y tiene {len(valores)}")
    return bytes(int(v, 16) for v in valores)



def leer_claves(ruta=FICHERO_CLAVES):
    """Lee la clave y el IV de claves_v4_1.h. Resultado: (clave, iv) bytes."""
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



def cifrar_trama(clave, iv, direccion, contador, texto):
    """Genera la trama (str base64, sin '\\n') que enviaría el Arduino.
    Parámetros: clave, iv (bytes), direccion (1/2), contador (int),
    texto (str o bytes). Resultado: str."""
    if isinstance(texto, str):
        texto = texto.encode("latin-1")
    cifrado = _xor_ctr(clave, iv, direccion, contador, texto)
    return base64.b64encode(struct.pack(">I", contador) + cifrado).decode("ascii")



def descifrar_trama(clave, iv, direccion, trama):
    """Descifra una trama. Resultado: (contador, texto str).
    Lanza ValueError si no es una trama válida."""
    crudo = base64.b64decode(trama.strip(), validate=True)
    if len(crudo) < 5:
        raise ValueError("Trama demasiado corta")
    contador = struct.unpack(">I", crudo[:4])[0]
    texto = _xor_ctr(clave, iv, direccion, contador, crudo[4:])
    return contador, texto.decode("latin-1")



# ==================================================================
#  COMANDOS DE LÍNEA
# ==================================================================

# Los mismos textos y contadores que cripto_autotest() en el Arduino
CASOS_PRUEBA = [
    (DIR_SAT_A_TIERRA, 1, "1:23.4:45.0*33\n"),
    (DIR_TIERRA_A_SAT, 70000, "7:90*5A"),
]



def comando_prueba():
    clave, iv = leer_claves()
    for direccion, contador, texto in CASOS_PRUEBA:
        trama = cifrar_trama(clave, iv, direccion, contador, texto)
        print(f"AUTOTEST dir={direccion} ctr={contador} -> {trama}")



def comando_generar():
    nueva = secrets.token_bytes(16)
    iv = secrets.token_bytes(9) + bytes(7)
    formato = lambda b: ", ".join(f"0x{x:02X}" for x in b)
    print("// Pega esto en claves_v4_1.h (y deja el MISMO fichero en satelite y tierra)\n")
    print("const uint8_t CRIPTO_CLAVE[16] PROGMEM = {\n  " + formato(nueva) + "\n};\n")
    print("const uint8_t CRIPTO_IV[16] PROGMEM = {\n  " + formato(iv) + "\n};")



def comando_descifrar(trama, sentido):
    clave, iv = leer_claves()
    direccion = DIR_TIERRA_A_SAT if sentido == "tierra" else DIR_SAT_A_TIERRA
    contador, texto = descifrar_trama(clave, iv, direccion, trama)
    print(f"contador = {contador}")
    print(texto)



def comando_test():
    """Comprueba este fichero contra el modo CTR estándar de pycryptodome."""
    clave, iv = leer_claves()
    for direccion, contador, texto in CASOS_PRUEBA + [
            (DIR_SAT_A_TIERRA, 123456, "x" * 200)]:                # 13 bloques
        propio = cifrar_trama(clave, iv, direccion, contador, texto)
        inicial = int.from_bytes(bloque_contador(iv, direccion, contador), "big")
        estandar = AES.new(clave, AES.MODE_CTR, nonce=b"", initial_value=inicial)
        esperado = base64.b64encode(struct.pack(">I", contador) +
                                    estandar.encrypt(texto.encode("latin-1"))).decode()
        assert propio == esperado, "No coincide con AES.MODE_CTR de pycryptodome"
        assert descifrar_trama(clave, iv, direccion, propio) == (contador, texto)
    print("OK: cifrado y descifrado coinciden con pycryptodome")



if __name__ == "__main__":
    orden = sys.argv[1] if len(sys.argv) > 1 else ""
    if orden == "generar":
        comando_generar()
    elif orden == "prueba":
        comando_prueba()
    elif orden == "descifrar" and len(sys.argv) >= 3:
        comando_descifrar(sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else "sat")
    elif orden == "test":
        comando_test()
    else:
        print(__doc__)
