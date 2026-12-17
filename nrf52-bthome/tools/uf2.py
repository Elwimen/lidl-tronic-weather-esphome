# PlatformIO post script: also write firmware.uf2 next to firmware.hex, for
# drag-and-drop flashing onto the XIAO-SENSE / XIAO-BOOT drive (double-tap reset).
from os.path import join

Import("env")  # noqa: F821  (provided by PlatformIO)

UF2_FAMILY_NRF52840 = "0xADA52840"
uf2conv = join(env.PioPlatform().get_package_dir("framework-arduinoadafruitnrf52"),  # noqa: F821
               "tools", "uf2conv", "uf2conv.py")

env.AddPostAction(  # noqa: F821
    "$BUILD_DIR/${PROGNAME}.hex",
    env.VerboseAction(  # noqa: F821
        '"$PYTHONEXE" "%s" -f %s -c -o "$BUILD_DIR/${PROGNAME}.uf2" "$BUILD_DIR/${PROGNAME}.hex"'
        % (uf2conv, UF2_FAMILY_NRF52840),
        "Building $BUILD_DIR/${PROGNAME}.uf2"))
