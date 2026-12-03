"""Detección de pose (webcam) + ritmos euclidianos en un solo script.

Flujo completo:
  webcam -> MediaPipe -> /pose ------------> OF (puerto 12345)
  OF -> /paleta ---------------------------> este script (puerto 12346)
  este script -> /euclides ----------------> OF (puerto 12345)
  OF -> /paleta, /ritmo, /secuencia -------> Plug Data (puerto 9000)
  OF -> /camara ---------------------------> este script (puerto 12346)

Instalar una vez:  pip install mediapipe opencv-python python-osc
"""

import os
import threading
import time
import urllib.request

import cv2
import numpy as np
import mediapipe as mp
from mediapipe.tasks import python
from mediapipe.tasks.python import vision
from mediapipe.tasks.python.vision import drawing_utils
from mediapipe.tasks.python.vision import drawing_styles

from pythonosc.dispatcher import Dispatcher
from pythonosc.osc_server import BlockingOSCUDPServer
from pythonosc.udp_client import SimpleUDPClient

# ------------------------------------------------------------------
# CONFIGURACIÓN
# ------------------------------------------------------------------
BASE_DIR = os.path.dirname(os.path.abspath(__file__))
MODEL_PATH = os.path.join(BASE_DIR, "pose_landmarker_lite.task")
MODEL_URL = "https://storage.googleapis.com/mediapipe-models/pose_landmarker/pose_landmarker_lite/float16/latest/pose_landmarker_lite.task"

CAMARA_INDEX = 0         # si tenés más de una cámara, probá 1, 2...
MOSTRAR_MASCARA = False  # True para ver también la máscara de segmentación
ESPEJAR = True           # efecto espejo

IP_LOCAL = "127.0.0.1"
PUERTO_OF = 12345        # Python -> OF   (/pose, /nopose y /euclides)
PUERTO_ENTRADA = 12346   # OF -> Python   (/paleta y /camara)
N_SONIDOS = 27           # mp3 por carpeta de paleta (1..27)

# Cambio de cámara: lo pide el hilo OSC (/camara N desde OF) o las teclas 0-9 de la
# ventana de video; lo aplica el bucle principal.
camara_pedida = {"indice": None}

osc_pose = SimpleUDPClient(IP_LOCAL, PUERTO_OF)
osc_euclides = SimpleUDPClient(IP_LOCAL, PUERTO_OF)


# ------------------------------------------------------------------
# ALGORITMO DE EUCLIDES (Bjorklund)
# ------------------------------------------------------------------
def euclidean(pulses, steps):
    """Distribuye 'pulses' notas lo más parejo posible en 'steps' pulsos.
    Devuelve una lista de 0 y 1, empezando siempre con un 1 (si hay notas)."""
    steps = max(1, int(steps))
    pulses = max(0, min(int(pulses), steps))   # evita pulsos fuera de rango
    if pulses == 0:
        return [0] * steps
    if pulses == steps:
        return [1] * steps

    pattern = []
    counts = [0] * (steps + 1)
    remainders = [0] * (steps + 1)
    divisor = steps - pulses
    remainders[0] = pulses
    level = 0
    while True:
        counts[level] = divisor // remainders[level]
        remainders[level + 1] = divisor % remainders[level]
        divisor = remainders[level]
        level += 1
        if remainders[level] <= 1:
            break
    counts[level] = divisor

    def build(level):
        if level == -1:
            pattern.append(0)
        elif level == -2:
            pattern.append(1)
        else:
            for _ in range(counts[level]):
                build(level - 1)
            if remainders[level] != 0:
                build(level - 2)

    build(level)
    pattern = pattern[::-1]
    i = pattern.index(1)
    return pattern[i:] + pattern[:i]


def on_paleta(address, *args):
    """Recibe /paleta sonidoA sonidoB steps pulses (sonidos 1..27) y responde
    /euclides con el patrón."""
    try:
        if len(args) < 4:
            print("Mensaje /paleta incompleto:", args)
            return
        tono_a, tono_b, steps, pulses = (int(x) for x in args[:4])
        tono_a = max(1, min(tono_a, N_SONIDOS))   # sonidos 1..27
        tono_b = max(1, min(tono_b, N_SONIDOS))
        steps = max(1, min(steps, 64))

        patron = euclidean(pulses, steps)
        pulsos_reales = sum(patron)

        osc_euclides.send_message("/euclides", [tono_a, tono_b, steps, pulsos_reales] + patron)
        print(f"paleta {tono_a}+{tono_b} | ({steps},{pulsos_reales}) -> "
              f"{''.join('x' if p else '.' for p in patron)}")
    except Exception as e:
        print("Error procesando /paleta:", e)


def on_camara(address, *args):
    """Recibe /camara N desde OF (teclas 0-9) y deja el pedido para el bucle principal."""
    try:
        camara_pedida["indice"] = int(args[0])
    except (IndexError, ValueError, TypeError):
        print("Mensaje /camara inválido:", args)


def abrir_camara(indice):
    """Abre la cámara 'indice'. Devuelve el VideoCapture o None si no abre o no da imagen."""
    cap = cv2.VideoCapture(indice, cv2.CAP_DSHOW)
    if not cap.isOpened():
        cap.release()
        return None
    ok, _ = cap.read()
    if not ok:
        cap.release()
        return None
    return cap


def iniciar_servidor_euclides():
    """Arranca el servidor OSC en un hilo de fondo."""
    dispatcher = Dispatcher()
    dispatcher.map("/paleta", on_paleta)
    dispatcher.map("/camara", on_camara)
    try:
        servidor = BlockingOSCUDPServer((IP_LOCAL, PUERTO_ENTRADA), dispatcher)
    except OSError:
        raise SystemExit(
            f"El puerto {PUERTO_ENTRADA} está ocupado. "
            "¿Sigue abierto otro pose_euclides.py?")
    hilo = threading.Thread(target=servidor.serve_forever, daemon=True)
    hilo.start()
    print(f"Escuchando /paleta en el puerto {PUERTO_ENTRADA}")
    return servidor


# ------------------------------------------------------------------
# POSE (MediaPipe + webcam)
# ------------------------------------------------------------------
def descargar_si_falta(url, destino):
    if not os.path.exists(destino):
        print(f"Descargando {os.path.basename(destino)}...")
        urllib.request.urlretrieve(url, destino)


def draw_landmarks_on_image(rgb_image, detection_result):
    annotated_image = np.copy(rgb_image)
    pose_landmark_style = drawing_styles.get_default_pose_landmarks_style()
    pose_connection_style = drawing_utils.DrawingSpec(color=(0, 255, 0), thickness=2)

    for pose_landmarks in detection_result.pose_landmarks:
        drawing_utils.draw_landmarks(
            image=annotated_image,
            landmark_list=pose_landmarks,
            connections=vision.PoseLandmarksConnections.POSE_LANDMARKS,
            landmark_drawing_spec=pose_landmark_style,
            connection_drawing_spec=pose_connection_style)

    return annotated_image


def enviar_pose(detection_result):
    """Manda los 33 landmarks a OF: /pose x0 y0 vis0 x1 y1 vis1 ..."""
    if detection_result.pose_landmarks:
        datos = []
        for lm in detection_result.pose_landmarks[0]:
            vis = lm.visibility if lm.visibility is not None else 0.0
            datos.extend([float(lm.x), float(lm.y), float(vis)])
        osc_pose.send_message("/pose", datos)
    else:
        osc_pose.send_message("/nopose", 1)


# ------------------------------------------------------------------
# PROGRAMA PRINCIPAL
# ------------------------------------------------------------------
def main():
    descargar_si_falta(MODEL_URL, MODEL_PATH)
    servidor = iniciar_servidor_euclides()
    # Detector en modo VIDEO (hace tracking entre frames)
    base_options = python.BaseOptions(model_asset_path=MODEL_PATH)
    options = vision.PoseLandmarkerOptions(
        base_options=base_options,
        running_mode=vision.RunningMode.VIDEO,
        output_segmentation_masks=MOSTRAR_MASCARA)
    detector = vision.PoseLandmarker.create_from_options(options)

    cap = cv2.VideoCapture(CAMARA_INDEX, cv2.CAP_DSHOW)
    if not cap.isOpened():
        servidor.shutdown()
        raise RuntimeError("No se pudo abrir la webcam. Probá con otro CAMARA_INDEX.")

    camara_actual = CAMARA_INDEX
    print(f"Cámara {camara_actual}. Teclas 0-9 (en OF o en la ventana de video) cambian de cámara.")
    print("Presioná 'q' o ESC sobre la ventana de video para salir.")
    t0 = time.time()

    try:
        while True:
            ok, frame_bgr = cap.read()
            if not ok:
                print("No se pudo leer un frame de la webcam.")
                break

            if ESPEJAR:
                frame_bgr = cv2.flip(frame_bgr, 1)

            frame_rgb = cv2.cvtColor(frame_bgr, cv2.COLOR_BGR2RGB)
            mp_image = mp.Image(image_format=mp.ImageFormat.SRGB, data=frame_rgb)

            # El timestamp debe ser en milisegundos y siempre creciente
            timestamp_ms = int((time.time() - t0) * 1000)
            detection_result = detector.detect_for_video(mp_image, timestamp_ms)

            enviar_pose(detection_result)

            annotated = draw_landmarks_on_image(frame_rgb, detection_result)
            cv2.imshow("Pose Landmarker", cv2.cvtColor(annotated, cv2.COLOR_RGB2BGR))

            if MOSTRAR_MASCARA and detection_result.segmentation_masks:
                mask = np.squeeze(detection_result.segmentation_masks[0].numpy_view())
                cv2.imshow("Segmentacion", (mask * 255).astype(np.uint8))

            tecla = cv2.waitKey(1) & 0xFF
            if tecla in (ord('q'), 27):
                break
            if ord('0') <= tecla <= ord('9'):
                camara_pedida["indice"] = tecla - ord('0')

            # Cambio de cámara (si la nueva no abre, se sigue con la actual)
            pedido = camara_pedida["indice"]
            if pedido is not None:
                camara_pedida["indice"] = None
                if pedido != camara_actual:
                    nueva = abrir_camara(pedido)
                    if nueva is None:
                        print(f"No se pudo abrir la cámara {pedido}; sigo con la {camara_actual}.")
                    else:
                        cap.release()
                        cap = nueva
                        camara_actual = pedido
                        print(f"Cámara {camara_actual}")
    finally:
        cap.release()
        detector.close()
        servidor.shutdown()
        cv2.destroyAllWindows()


if __name__ == "__main__":
    main()