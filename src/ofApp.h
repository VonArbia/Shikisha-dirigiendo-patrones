#pragma once

#include "ofMain.h"
#include "ofxOsc.h"
#include <array>
#include <vector>

class ofApp : public ofBaseApp {
public:
	void setup() override;
	void update() override;
	void draw() override;
	void keyPressed(int key) override;
	void windowResized(int w, int h) override;
	void cambiarPantalla(); // tecla P: siguiente monitor

private:
	// --- Helpers de dibujo ---
	int frameCount() const; // equivalente a frameCount de p5 (empieza en 1)
	void dibujarModo1();
	void dibujarModo2();
	void dibujarModo3();
	void dibujarSeigaihaEn(float x, float y, int maxNivel, float velocidad);
	void seigaihaConcentrico(float radio, int nivel, int maxNivel, float factorEscala);
	void unidadSayagataModulo(float x, float grosor);
	void escherKikkouFractal(float radio, int nivel, int maxNivel, float factorEscala);
	void lineaProject(float x1, float y1, float x2, float y2, float grosor); // strokeCap(PROJECT)

	// --- Colores ---
	ofColor color1;
	ofColor color2;
	ofColor colorRosa, colorAzul, colorNaranja;
	int tonoObjetivo = 0;
	float interpolacionColor = 0;

	// --- Modo ---
	int modo = 1;

	// --- Variables discretas ---
	int nivelModo1 = 2; // 0..4
	int velocidadModo1 = 2; // 0..4

	int mutacionModo2 = 2; // 0..5
	int grillasModo2 = 15; // 6..35

	int nivelModo3 = 1; // 0..2
	int tamanoModo3 = 2; // 0..4

	// --- Modo 3 ---
	float anguloBaseEscher = 0;
	float direccionRotacion = 0.5f;
	static constexpr float grosorTrazoEscher = 3; // fijo

	// --- Modo 2 ---
	int semillaModo2 = 42;

	// --- Control corporal ---
	void recibirOsc();
	void aplicarControlCorporal();
	void dibujarDebug();

	// --- Control corporal por OSC ---
	struct Punto {
		float x = 0.5f;
		float y = 0.5f;
		float vis = 0;
	};

	static constexpr int PUERTO_OSC = 12345;
	static constexpr int N_LANDMARKS = 33;

	ofxOscReceiver receptorOsc;
	Punto pose[N_LANDMARKS];
	bool hayPose = false;
	uint64_t ultimoMensajeMs = 0;
	bool controlCorporal = true; // tecla O para activar/desactivar
	bool mostrarDebug = false; // tecla H para mostrar/ocultar

	float sA = 0.5f; // altura suavizada mano "derecha" (0..1)
	float sB = 0.5f; // altura suavizada mano "izquierda" (0..1)

	// --- Sonido: paleta + ritmo euclidiano ---
	void actualizarSonido();
	void calcularPropuestaSonora(std::array<int, 4> & p);
	void enviarPaletaAPython(const std::array<int, 4> & p);
	void enviarAPlugData();
	void construirSecuencia(); // asigna a cada pulso del ritmo un sonido del abanico [paletaA..paletaB]

	static constexpr int PUERTO_PYTHON = 12346;
	static constexpr int PUERTO_PD = 9000;
	static constexpr int NUM_SONIDOS = 27; // mp3 por carpeta de paleta (1.mp3 ... 27.mp3)

	ofxOscSender emisorPython;
	ofxOscSender emisorPD;

	std::array<int, 4> ultimaEnviada = { -1, -1, -1, -1 }; // {tonoA, tonoB, steps, pulsos}
	std::array<int, 4> pendiente = { -1, -1, -1, -1 };
	uint64_t tPendiente = 0;
	uint64_t tEnvioPython = 0;
	bool esperandoRespuesta = false;

	int paletaA = 0, paletaB = 0, ritmoSteps = 0, ritmoPulsos = 0;
	std::vector<int> ritmo; // patrón euclidiano (0/1)
	std::vector<int> secuencia; // 0 = silencio, 1..27 = sonido a tocar
	int variacion = 0; // cambia con cada ritmo nuevo para que no suene siempre igual
	uint64_t ultimoEnvioPD = 0;

	// --- Paleta sonora: una por modo de dibujo ---
	// 1 = Seigaiha, 2 = Ichimatsu/Sayagata, 3 = Kikkou
	// Plug Data la usa para elegir la carpeta de sonidos (paleta1, paleta2, paleta3)
	void enviarPaletaSonoraAPlugData();
	int paletaSonora = 1;
	int ultimaPaletaSonoraEnviada = -1;
	uint64_t ultimoEnvioPaletaSonora = 0;

	// --- Silueta del usuario (mismo dibujo que Ecosystem::drawSilhouette del ejemplo) ---
	void dibujarSilueta();
	bool mostrarSilueta = true; // tecla V
	ofMesh silMesh; // malla de triángulos reutilizable
	ofFbo fboSilueta; // máscara de la silueta (solo importa el alfa)
	ofFbo fboFondo; // capa de abajo: los patrones del modo
	ofShader shaderMultiply; // fondo * color de silueta (multiply tipo Photoshop)
	void reservarFbos(int w, int h);
	void cargarShaderMultiply();
	void dibujarEscena(); // fondo + patrón del modo actual
	ofColor colorSilueta = ofColor(90, 225, 255); // celeste cian
	std::array<glm::vec2, 13> silJoint {}; // 13 articulaciones suavizadas (0..1): 9 de torso/brazos/cabeza + 4 de piernas
	std::array<bool, 13> silOk {}; // false = articulación no visible (no se dibuja)
	bool silFresh = true; // true = todavía no hay cuerpo

	// --- Gestos de piernas ---
	// Agacharse (distancia vertical cadera-tobillo) -> volumen bajo en Plug Data (todo o nada, sin gradiente)
	// Abrir las piernas (distancia entre tobillos)  -> pitch en Plug Data
	// Ambas distancias se miden en "anchos de hombros", así no dependen de qué tan lejos estés de la cámara.
	void actualizarFxPiernas();
	void enviarFxAPlugData();

	static constexpr float ASPECTO_CAMARA = 4.0f / 3.0f; // ancho/alto de la cámara (640x480). Si usás 1280x720 poné 16.0f/9.0f
	// Sin calibrar se usan estos valores fijos. Con la tecla C (estando parado) se calibra a tu cuerpo y tu cámara:
	// agachado = por debajo del 75% de lo que medís parado, parado de nuevo = por encima del 87%
	static constexpr float UMBRAL_AGACHARSE = 1.5f; // cadera-tobillo / ancho de hombros
	static constexpr float UMBRAL_PARARSE = 1.75f; // (histéresis: evita que parpadee)
	static constexpr float FRACCION_AGACHARSE = 0.75f;
	static constexpr float FRACCION_PARARSE = 0.87f;
	static constexpr float VOLUMEN_PARADO = 1.0f; // volumen normal / alto
	static constexpr float VOLUMEN_AGACHADO = 0.2f; // volumen bajo
	static constexpr float APERTURA_JUNTAS = 0.8f; // tobillo-tobillo / ancho de hombros con las piernas juntas
	static constexpr float APERTURA_ABIERTAS = 2.5f; // ... piernas bien abiertas (pitch al máximo)
	static constexpr float PITCH_MAX_SEMITONOS = 12.0f; // piernas abiertas = +12 semitonos (una octava arriba)

	float ratioAgachado = 0, ratioApertura = 0; // valores crudos (para calibrar mirando el panel de debug)
	float ratioAgachadoSuave = 0; // ratioAgachado filtrado (el que decide)
	float ratioParado = 0; // lo que mide estando parado (tecla C). 0 = sin calibrar
	uint64_t ultimoEnvioFx = 0;
	bool estaAgachado = false; // estado todo-o-nada
	float objApertura = 0; // 0..1 sin suavizar
	float aperturaPiernas = 0; // 0..1 suavizado -> pitch
	float ultVolumenEnviado = -1, ultPitchEnviado = -99;

	bool pantallaCompleta = false; // tecla F
};