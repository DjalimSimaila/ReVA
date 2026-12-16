"""Lance ReVA avec la caméra du téléphone (DroidCam, Windows).

OpenCV plante en ouvrant la caméra virtuelle DroidCam : ffmpeg la lit à sa place et ce
script redonne les images au jeu en MJPEG HTTP, sur 127.0.0.1 uniquement.

Usage : python tools/droidcam.py [options du jeu]     (par défaut : --miroir --fps)
Tout s'arrête quand le jeu est fermé.
"""
import os
import subprocess
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

MSYS_BIN = r"C:\msys64\ucrt64\bin"
BUILD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build-win")
GAME = os.path.join(BUILD, "CoursOpenCv.exe")

cond = threading.Condition()
latest, num = None, 0


def grab(proc):
    """Découpe la sortie de ffmpeg en JPEG et ne garde que le plus récent."""
    global latest, num
    buf = b""
    while chunk := proc.stdout.read1(1 << 16):
        buf += chunk
        while (end := buf.find(b"\xff\xd9")) >= 0:
            start = buf.find(b"\xff\xd8")
            jpg, buf = buf[start:end + 2], buf[end + 2:]
            with cond:
                latest, num = jpg, num + 1
                cond.notify_all()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path != "/":
            return self.send_error(404)
        self.send_response(200)
        self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
        self.end_headers()
        seen = 0
        try:
            while True:
                with cond:
                    if not cond.wait_for(lambda: num > seen, 10):
                        return
                    jpg, seen = latest, num
                self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\n"
                                 b"Content-Length: %d\r\nX-Frame-Id: %d\r\n\r\n"
                                 % (len(jpg), seen) + jpg + b"\r\n")
        except OSError:
            pass  # le jeu a fermé la connexion


def main():
    if not os.path.exists(GAME):
        print("Jeu introuvable, compile-le d'abord :", os.path.normpath(GAME))
        return 1
    ffmpeg = subprocess.Popen(
        [os.path.join(MSYS_BIN, "ffmpeg.exe"), "-hide_banner", "-loglevel", "error",
         "-fflags", "nobuffer", "-rtbufsize", "64M",
         "-f", "dshow", "-video_size", "1280x720", "-framerate", "30",
         "-i", "video=DroidCam Video",
         "-c:v", "mjpeg", "-q:v", "3", "-pix_fmt", "yuvj420p",
         "-flush_packets", "1", "-f", "image2pipe", "-"],
        stdout=subprocess.PIPE, stdin=subprocess.DEVNULL)
    try:
        threading.Thread(target=grab, args=(ffmpeg,), daemon=True).start()
        with cond:
            if not cond.wait_for(lambda: num > 0, 10):
                print("Aucune image : ouvre le client DroidCam et connecte le telephone.")
                return 1
        # Port 0 : Windows choisit un port libre.
        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        server.daemon_threads = True
        threading.Thread(target=server.serve_forever, daemon=True).start()
        env = dict(os.environ, PATH=MSYS_BIN + os.pathsep + os.environ["PATH"])
        return subprocess.call(
            [GAME, f"http://127.0.0.1:{server.server_port}/", "../input_camera.yaml",
             *(sys.argv[1:] or [])],
            cwd=BUILD, env=env)
    except KeyboardInterrupt:
        return 0
    finally:
        ffmpeg.kill()


if __name__ == "__main__":
    sys.exit(main())
