"""PlatformIO, before `upload` and `uploadfs`: asks the running bridge to put the modem to rest and restart
into the chip's flashing mode itself (flash_request_task in main/main.c). Without it, esptool's reset cuts the
modem off mid dial tone and it hangs until power-cycled. A board on older firmware just doesn't answer: the
upload goes on as before after 3 s."""
import time

Import("env")  # noqa: F821, given by PlatformIO

REQUEST = b"\r\nsaturn-bridge flash\r\n"
ANSWER = b"Flash requested"


def put_modem_to_rest(source, target, env):
    import serial

    env.AutodetectUploadPort()
    port = env.subst("$UPLOAD_PORT")
    if not port:
        print("Modem: no upload port found, flashing without putting it to rest")
        return
    # pyserial's default, DTR and RTS both on, is the one state that doesn't reset the board: it applies DTR
    # first, so asking for both off goes through "RTS on, DTR off", the auto-reset circuit's reset.
    try:
        s = serial.Serial(port, 115200, timeout=0.1)
    except serial.SerialException as e:
        print(f"Modem: can't open {port} ({e}), flashing without putting it to rest")
        return
    with s:
        s.reset_input_buffer()
        s.write(REQUEST)
        seen, end = b"", time.time() + 3
        while time.time() < end and ANSWER not in seen:
            seen += s.read(256)
    if ANSWER in seen:
        time.sleep(1.5)  # modem_shutdown takes 0.8 s, then the restart into flashing mode
        print("Modem put to rest, the bridge is waiting in flashing mode")
    else:
        print("Modem: the bridge didn't answer (older firmware?): power-cycle the modem after flashing")


env.AddPreAction("upload", put_modem_to_rest)
env.AddPreAction("uploadfs", put_modem_to_rest)
