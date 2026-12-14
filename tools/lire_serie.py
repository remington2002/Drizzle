"""Lit le port série du maître SANS réinitialiser la carte.

Idf monitor relâche DTR/RTS et provoque un reboot ; ici on les laisse au
niveau bas dès l'ouverture, pour observer le boîtier en train de tourner.
"""
import sys
import time

import serial


def lire(port, secondes):
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.2
    # Ordre qui compte : DTR/RTS bas AVANT l'ouverture, sinon l'ESP32 redémarre.
    s.dtr = False
    s.rts = False
    s.open()
    fin = time.time() + secondes
    while time.time() < fin:
        data = s.read(4096)
        if data:
            sys.stdout.write(data.decode("utf-8", "replace"))
            sys.stdout.flush()
    s.close()


if __name__ == "__main__":
    lire(sys.argv[1] if len(sys.argv) > 1 else "COM4",
         float(sys.argv[2]) if len(sys.argv) > 2 else 15)
