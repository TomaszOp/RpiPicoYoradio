# build_stamp.py – skrypt PlatformIO (extra_scripts = pre:../tools/build_stamp.py).
# Odświeża czas modyfikacji src/main.cpp przed każdą kompilacją, żeby __DATE__/__TIME__ w linii „Kompilacja:”
# zawsze pokazywały czas tej kompilacji (rozpoznanie, która wersja jest wgrana).
Import("env")
import os

main = os.path.join(env.subst("$PROJECT_SRC_DIR"), "main.cpp")
if os.path.exists(main):
    os.utime(main, None)
