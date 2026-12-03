#include "ofApp.h"
#include "GLFW/glfw3.h" // para elegir el monitor (viene con openFrameworks)

using std::max;
using std::min;

// En p5 se usaba angleMode(DEGREES): estos helpers replican ese comportamiento
static float sinD(float deg) { return sin(ofDegToRad(deg)); }
static float cosD(float deg) { return cos(ofDegToRad(deg)); }
// ---------------- Silueta (basada en Ecosystem.h del ejemplo) ----------------
namespace {
enum SilJoint { J_NOSE,
	J_LSH,
	J_RSH,
	J_LEL,
	J_REL,
	J_LWR,
	J_RWR,
	J_LHIP,
	J_RHIP,
	J_LKN,
	J_RKN,
	J_LAN,
	J_RAN,
	J_COUNT };

// Las articulaciones desde J_LKN en adelante (piernas) solo se dibujan en la silueta.
// Los gestos de piernas (volumen/pitch) leen `pose` directamente, no estas articulaciones.
constexpr int J_PRIMERA_PIERNA = J_LKN;

// Índice del landmark de MediaPipe Pose que corresponde a cada articulación
const int LM_SIL[J_COUNT] = { 0, 11, 12, 13, 14, 15, 16, 23, 24, 25, 26, 27, 28 };

// Segmentos del cuerpo: brazos, línea de hombros, costados y línea de caderas
const int kSeg[12][2] = { { J_LSH, J_LEL }, { J_LEL, J_LWR }, { J_RSH, J_REL }, { J_REL, J_RWR },
	{ J_LSH, J_RSH }, { J_LSH, J_LHIP }, { J_RSH, J_RHIP }, { J_LHIP, J_RHIP },
	{ J_LHIP, J_LKN }, { J_LKN, J_LAN }, { J_RHIP, J_RKN }, { J_RKN, J_RAN } };

// Elipse como abanico de triángulos dentro de una malla
void silFanE(ofMesh & m, float x, float y, float rx, float ry, const ofColor & c, int n) {
	const auto base = static_cast<ofIndexType>(m.getNumVertices());
	m.addVertex(glm::vec3(x, y, 0.f));
	m.addColor(c);
	for (int i = 0; i < n; ++i) {
		const float a = TWO_PI * i / n;
		m.addVertex(glm::vec3(x + std::cos(a) * rx, y + std::sin(a) * ry, 0.f));
		m.addColor(c);
	}
	for (int i = 0; i < n; ++i) {
		m.addIndex(base);
		m.addIndex(base + 1 + i);
		m.addIndex(base + 1 + (i + 1) % n);
	}
}
void silFan(ofMesh & m, float x, float y, float r, const ofColor & c, int n) {
	silFanE(m, x, y, r, r, c, n);
}
void silTri3(ofMesh & m, const glm::vec2 & a, const glm::vec2 & b, const glm::vec2 & c, const ofColor & col) {
	const auto base = static_cast<ofIndexType>(m.getNumVertices());
	for (const auto & p : { a, b, c }) {
		m.addVertex(glm::vec3(p.x, p.y, 0.f));
		m.addColor(col);
	}
	m.addIndex(base);
	m.addIndex(base + 1);
	m.addIndex(base + 2);
}
// Cápsula: segmento con extremos redondos
void silCapsule(ofMesh & m, const glm::vec2 & a, const glm::vec2 & b, float w, const ofColor & c) {
	silFan(m, a.x, a.y, w * .5f, c, 16);
	silFan(m, b.x, b.y, w * .5f, c, 16);
	const glm::vec2 d = b - a;
	const float len = glm::length(d);
	if (len < 1.f) return;
	const glm::vec2 n = glm::vec2(-d.y, d.x) * (w * .5f / len);
	silTri3(m, a + n, b + n, b - n, c);
	silTri3(m, a + n, b - n, a - n, c);
}
} // namespace
//--------------------------------------------------------------
void ofApp::setup() {
	ofSetFrameRate(60);
	ofSetCircleResolution(100);
	ofEnableAntiAliasing();
	ofEnableSmoothing();

	color2 = ofColor::fromHex(0xf3f3f3);
	colorRosa = ofColor::fromHex(0xe95295);
	colorAzul = ofColor::fromHex(0x00a0e9);
	colorNaranja = ofColor::fromHex(0xf39800);
	color1 = colorRosa;

	receptorOsc.setup(PUERTO_OSC);

	emisorPython.setup("127.0.0.1", PUERTO_PYTHON);
	emisorPD.setup("127.0.0.1", PUERTO_PD);
	ofSetEscapeQuitsApp(false); // ESC ya no cierra la app: sale de pantalla completa
	reservarFbos(ofGetWidth(), ofGetHeight());
	cargarShaderMultiply();
}

//--------------------------------------------------------------
int ofApp::frameCount() const {
	return ofGetFrameNum() + 1;
}

//--------------------------------------------------------------
void ofApp::update() {
	recibirOsc();
	if (controlCorporal && hayPose)
		aplicarControlCorporal();
	else {
		estaAgachado = false; // sin cuerpo: los efectos vuelven a neutro
		objApertura = 0;
	}
	actualizarFxPiernas();
	actualizarSonido();
	// Transición global de color (igual que en p5: lerp acumulativo)
	interpolacionColor = ofClamp(interpolacionColor + 0.05f, 0, 1);
	if (tonoObjetivo == 0) color1 = color1.getLerped(colorRosa, interpolacionColor);
	if (tonoObjetivo == 1) color1 = color1.getLerped(colorAzul, interpolacionColor);
	if (tonoObjetivo == 2) color1 = color1.getLerped(colorNaranja, interpolacionColor);
}

//--------------------------------------------------------------
void ofApp::draw() {
	if (mostrarSilueta) {
		fboFondo.begin(); // capa de abajo
		dibujarEscena();
		fboFondo.end();
		dibujarSilueta(); // máscara + composición multiply
	} else {
		dibujarEscena();
	}
	if (mostrarDebug) dibujarDebug();
}

//--------------------------------------------------------------
void ofApp::dibujarEscena() {
	ofBackground(color2);

	if (modo == 1)
		dibujarModo1();
	else if (modo == 2)
		dibujarModo2();
	else if (modo == 3)
		dibujarModo3();
}

//--------------------------------------------------------------
void ofApp::reservarFbos(int w, int h) {
	ofFbo::Settings s;
	s.width = w;
	s.height = h;
	s.internalformat = GL_RGBA;
	s.textureTarget = GL_TEXTURE_2D; // coordenadas normalizadas (no rectangle)
	s.useDepth = false;
	s.numSamples = 4; // MSAA
	s.minFilter = GL_LINEAR;
	s.maxFilter = GL_LINEAR;
	s.wrapModeHorizontal = GL_CLAMP_TO_EDGE;
	s.wrapModeVertical = GL_CLAMP_TO_EDGE;
	fboFondo.allocate(s);
	fboSilueta.allocate(s);
}

//--------------------------------------------------------------
void ofApp::cargarShaderMultiply() {
	std::string vert, frag;
	if (ofIsGLProgrammableRenderer()) {
		vert = R"(#version 150
uniform mat4 modelViewProjectionMatrix;
in vec4 position;
void main() { gl_Position = modelViewProjectionMatrix * position; })";
		frag = R"(#version 150
uniform sampler2D tFondo;
uniform sampler2D tSil;
uniform vec2 res;
uniform vec3 colSil;
uniform float flipY;
out vec4 fragColor;
void main() {
	vec2 uv = gl_FragCoord.xy / res;
	if (flipY > 0.5) uv.y = 1.0 - uv.y;
	vec3 base = texture(tFondo, uv).rgb;
	float a = texture(tSil, uv).a;
	fragColor = vec4(mix(base, base * colSil, a), 1.0);   // multiply tipo Photoshop
})";
	} else {
		vert = R"(#version 120
void main() { gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex; })";
		frag = R"(#version 120
uniform sampler2D tFondo;
uniform sampler2D tSil;
uniform vec2 res;
uniform vec3 colSil;
uniform float flipY;
void main() {
	vec2 uv = gl_FragCoord.xy / res;
	if (flipY > 0.5) uv.y = 1.0 - uv.y;
	vec3 base = texture2D(tFondo, uv).rgb;
	float a = texture2D(tSil, uv).a;
	gl_FragColor = vec4(mix(base, base * colSil, a), 1.0);
})";
	}
	shaderMultiply.setupShaderFromSource(GL_VERTEX_SHADER, vert);
	shaderMultiply.setupShaderFromSource(GL_FRAGMENT_SHADER, frag);
	if (ofIsGLProgrammableRenderer()) shaderMultiply.bindDefaults();
	shaderMultiply.linkProgram();
}

//==============================================================
// MODO 1: SEIGAIHA
//==============================================================
void ofApp::dibujarModo1() {
	int maxNivel = floor(ofMap(nivelModo1, 0, 4, 1, 5));
	float velocidad = ofMap(velocidadModo1, 0, 4, 0.5f, 4);

	for (int y = -300; y <= ofGetHeight() + 300; y += 150) {
		for (int x = -300; x <= ofGetWidth() + 300; x += 300) {
			dibujarSeigaihaEn(x, y, maxNivel, velocidad);
		}
		for (int x = -150; x <= ofGetWidth() + 300; x += 300) {
			dibujarSeigaihaEn(x, y + 75, maxNivel, velocidad);
		}
	}
}

void ofApp::dibujarSeigaihaEn(float x, float y, int maxNivel, float velocidad) {
	ofPushMatrix();
	ofTranslate(x, y);
	float desfase = (x * 0.4f) + (y * 0.4f);
	float t = frameCount() * velocidad + desfase;
	float radioDinamico = ofMap(sinD(t), -1, 1, 200, 360);
	float factorEscalaDinamico = ofMap(cosD(t), -1, 1, 0.45f, 0.7f);
	seigaihaConcentrico(radioDinamico, 0, maxNivel, factorEscalaDinamico);
	ofPopMatrix();
}

void ofApp::seigaihaConcentrico(float radio, int nivel, int maxNivel, float factorEscala) {
	if (nivel > maxNivel || radio < 2 || nivel > 5) return;

	ofFill();
	ofSetColor(nivel % 2 == 0 ? color1 : color2);
	ofDrawCircle(0, 0, radio * 0.5f); // en p5 ellipse recibe el diámetro

	seigaihaConcentrico(radio * factorEscala, nivel + 1, maxNivel, factorEscala);
}

//==============================================================
// MODO 2: ICHIMATSU -> SAYAGATA
//==============================================================
void ofApp::dibujarModo2() {
	float umbralMutacion = ofMap(mutacionModo2, 0, 5, 0, 1);
	int boxSize = max(15, (int)ceil((float)ofGetWidth() / grillasModo2));

	if (frameCount() % 30 == 0) {
		semillaModo2 = floor(ofRandom(0, 10000));
	}
	ofSetRandomSeed(semillaModo2);

	for (int y = 0; y < ofGetHeight() + boxSize; y += boxSize) {
		for (int x = 0; x < ofGetWidth() + boxSize; x += boxSize) {
			bool esCeldaColor = ((x / boxSize) + (y / boxSize)) % 2 == 0;
			float probabilidadGlitch = ofRandom(0, 1);

			ofPushMatrix();
			ofTranslate(x + boxSize / 2.0f, y + boxSize / 2.0f);

			if (probabilidadGlitch < umbralMutacion) {
				float anchoSayagata = boxSize / 6.0f;
				float grosor = ofMap(mutacionModo2, 0, 5, 2, 6);
				ofSetColor(color1);
				ofRotateDeg(frameCount() * 0.2f + (x + y));
				unidadSayagataModulo(anchoSayagata, grosor);
			} else {
				ofFill();
				ofSetColor(esCeldaColor ? color1 : color2);
				ofDrawRectangle(-boxSize / 2.0f, -boxSize / 2.0f, boxSize, boxSize);
			}
			ofPopMatrix();
		}
	}
}

void ofApp::unidadSayagataModulo(float x, float g) {
	lineaProject(0, -x, 0, x, g);
	lineaProject(-x, 0, x, 0, g);
	lineaProject(0, -x, x, -x, g);
	lineaProject(x, 0, x, x, g);
	lineaProject(0, x, -x, x, g);
	lineaProject(-x, 0, -x, -x, g);
	lineaProject(x, -x, x, -2 * x, g);
	lineaProject(x, x, 2 * x, x, g);
	lineaProject(-x, x, -x, 2 * x, g);
	lineaProject(-x, -x, -2 * x, -x, g);
}

// Línea con grosor real y extremos "PROJECT" (como strokeCap(PROJECT) de p5).
// ofSetLineWidth no es confiable para grosores > 1, así que se dibuja un rectángulo.
void ofApp::lineaProject(float x1, float y1, float x2, float y2, float grosor) {
	glm::vec2 a(x1, y1), b(x2, y2);
	glm::vec2 d = b - a;
	float len = glm::length(d);
	if (len < 1e-6f) return;
	d /= len;
	a -= d * (grosor * 0.5f);
	b += d * (grosor * 0.5f);
	glm::vec2 n(-d.y * grosor * 0.5f, d.x * grosor * 0.5f);

	ofFill();
	ofBeginShape();
	ofVertex(a.x + n.x, a.y + n.y);
	ofVertex(b.x + n.x, b.y + n.y);
	ofVertex(b.x - n.x, b.y - n.y);
	ofVertex(a.x - n.x, a.y - n.y);
	ofEndShape(true);
}

//==============================================================
// MODO 3: ESCHER / KIKKOU
//==============================================================
void ofApp::dibujarModo3() {
	int profundidadEscher = floor(ofMap(nivelModo3, 0, 2, 1, 3));
	float radioInicialKikkou = ofMap(tamanoModo3, 0, 4, 100, 240);
	float escalaEscherAutomatica = ofMap(sinD(frameCount() * 0.2f), -1, 1, 0.40f, 0.52f);

	anguloBaseEscher += direccionRotacion;

	ofPushMatrix();
	ofTranslate(ofGetWidth() / 2.0f, ofGetHeight() / 2.0f);
	ofRotateDeg(anguloBaseEscher);
	escherKikkouFractal(radioInicialKikkou, 0, profundidadEscher, escalaEscherAutomatica);
	ofPopMatrix();
}

void ofApp::escherKikkouFractal(float radio, int nivel, int maxNivel, float factorEscala) {
	if (nivel > maxNivel || radio < 4 || nivel > 3) return;

	// Hexágono: vértices a 30°, 90°, 150°, 210°, 270°, 330°
	glm::vec2 v[6];
	for (int i = 0; i < 6; i++) {
		float ang = 30 + 60 * i;
		v[i] = glm::vec2(radio * cosD(ang), radio * sinD(ang));
	}

	ofPath hex;
	hex.setFilled(false);
	hex.setStrokeColor(color1);
	hex.setStrokeWidth(max(1.0f, grosorTrazoEscher - nivel));
	hex.moveTo(v[0].x, v[0].y);
	for (int i = 1; i < 6; i++)
		hex.lineTo(v[i].x, v[i].y);
	hex.close();
	hex.draw();

	float nuevoRadio = radio * factorEscala;
	float subRotacion = frameCount() * 0.1f;

	for (int i = 0; i < 6; i++) {
		ofPushMatrix();
		ofTranslate(v[i].x, v[i].y);
		ofRotateDeg(subRotacion);
		escherKikkouFractal(nuevoRadio, nivel + 1, maxNivel, factorEscala);
		ofPopMatrix();
	}
}

//--------------------------------------------------------------
void ofApp::keyPressed(int key) {
	if (key < 0 || key > 255) return;
	key = tolower(key);
	if (key == 'o') controlCorporal = !controlCorporal;
	if (key == 'h') mostrarDebug = !mostrarDebug;
	if (key == 'v') mostrarSilueta = !mostrarSilueta;
	if (key == 'c' && ratioAgachadoSuave > 0.3f) { // calibrar "parado": pararse derecho en cámara y apretar C
		ratioParado = ratioAgachadoSuave;
		estaAgachado = false;
	}
	if (key == 'f') {
		pantallaCompleta = !pantallaCompleta;
		ofSetFullscreen(pantallaCompleta);
		if (pantallaCompleta)
			ofHideCursor();
		else
			ofShowCursor();
	}
	if (key >= '0' && key <= '9') { // cambia la cámara del script de Python
		ofxOscMessage mc;
		mc.setAddress("/camara");
		mc.addIntArg(key - '0');
		emisorPython.sendMessage(mc, false);
	}
	if (key == 'p') cambiarPantalla(); // pasa la ventana (o el full screen) al siguiente monitor
	if (key == 27 && pantallaCompleta) { // ESC sale de pantalla completa
		pantallaCompleta = false;
		ofSetFullscreen(false);
		ofShowCursor();
	}

	if (key == 'm') {
		modo++;
		if (modo > 3) modo = 1;
	}

	if (key == 'a') {
		tonoObjetivo = 0;
		interpolacionColor = 0;
	}
	if (key == 's') {
		tonoObjetivo = 1;
		interpolacionColor = 0;
	}
	if (key == 'd') {
		tonoObjetivo = 2;
		interpolacionColor = 0;
	}

	if (key == 'j') {
		if (modo == 1) nivelModo1 = max(0, nivelModo1 - 1);
		if (modo == 2) mutacionModo2 = max(0, mutacionModo2 - 1);
		if (modo == 3) nivelModo3 = max(0, nivelModo3 - 1);
	}
	if (key == 'l') {
		if (modo == 1) nivelModo1 = min(4, nivelModo1 + 1);
		if (modo == 2) mutacionModo2 = min(5, mutacionModo2 + 1);
		if (modo == 3) nivelModo3 = min(2, nivelModo3 + 1);
	}
	if (key == 'i') {
		if (modo == 1) velocidadModo1 = min(4, velocidadModo1 + 1);
		if (modo == 2) grillasModo2 = min(35, grillasModo2 + 2);
		if (modo == 3) tamanoModo3 = min(4, tamanoModo3 + 1);
	}
	if (key == 'k') {
		if (modo == 1) velocidadModo1 = max(0, velocidadModo1 - 1);
		if (modo == 2) grillasModo2 = max(6, grillasModo2 - 2);
		if (modo == 3) tamanoModo3 = max(0, tamanoModo3 - 1);
	}

	if (modo == 3) {
		if (key == 'q') direccionRotacion -= 0.25f;
		if (key == 'w') direccionRotacion += 0.25f;
	}
}

//--------------------------------------------------------------
// Tecla P: pasa al siguiente monitor. En pantalla completa cambia el full screen de
// monitor; en ventana, mueve la ventana al centro del siguiente monitor.
void ofApp::cambiarPantalla() {
	auto * ventana = dynamic_cast<ofAppGLFWWindow *>(ofGetCurrentWindow().get());
	if (!ventana) return;
	GLFWwindow * w = ventana->getGLFWWindow();

	int n = 0;
	GLFWmonitor ** mons = glfwGetMonitors(&n);
	if (n < 2) return; // un solo monitor: no hay a dónde cambiar

	// Monitor actual = el que contiene el centro de la ventana
	int wx, wy, ww, wh;
	glfwGetWindowPos(w, &wx, &wy);
	glfwGetWindowSize(w, &ww, &wh);
	const int cx = wx + ww / 2, cy = wy + wh / 2;
	int actual = 0;
	for (int i = 0; i < n; ++i) {
		int mx, my;
		glfwGetMonitorPos(mons[i], &mx, &my);
		const GLFWvidmode * vm = glfwGetVideoMode(mons[i]);
		if (cx >= mx && cx < mx + vm->width && cy >= my && cy < my + vm->height) actual = i;
	}

	const int sig = (actual + 1) % n;
	const GLFWvidmode * vm = glfwGetVideoMode(mons[sig]);

	if (pantallaCompleta) {
		glfwSetWindowMonitor(w, mons[sig], 0, 0, vm->width, vm->height, vm->refreshRate);
	} else {
		int mx, my;
		glfwGetMonitorPos(mons[sig], &mx, &my);
		glfwSetWindowPos(w, mx + (vm->width - ww) / 2, my + (vm->height - wh) / 2);
	}
}

//--------------------------------------------------------------
void ofApp::windowResized(int w, int h) {
	// El resto del código usa ofGetWidth()/ofGetHeight(); el FBO de la silueta debe seguir el tamaño
	if (w > 0 && h > 0) reservarFbos(w, h);
}

//--------------------------------------------------------------
void ofApp::recibirOsc() {
	while (receptorOsc.hasWaitingMessages()) {
		ofxOscMessage m;
		receptorOsc.getNextMessage(m);

		if (m.getAddress() == "/pose" && m.getNumArgs() >= N_LANDMARKS * 3) {
			for (int i = 0; i < N_LANDMARKS; i++) {
				pose[i].x = m.getArgAsFloat(i * 3);
				pose[i].y = m.getArgAsFloat(i * 3 + 1);
				pose[i].vis = m.getArgAsFloat(i * 3 + 2);
			}
			hayPose = true;
			ultimoMensajeMs = ofGetElapsedTimeMillis();

			// Suavizado de la silueta contra el temblor (igual que PoseInput del ejemplo)
			for (int j = 0; j < J_COUNT; ++j) {
				const Punto & lm = pose[LM_SIL[j]];
				glm::vec2 p(lm.x, lm.y);
				// Piernas: solo se usan si MediaPipe las ve (si no, quedan fuera del cuadro)
				const bool visible = (j < J_PRIMERA_PIERNA) || lm.vis > 0.5f;
				if (visible) {
					// si recién aparece (o es el primer frame) se coloca directo, sin deslizar
					silJoint[j] = (silFresh || !silOk[j]) ? p : glm::mix(silJoint[j], p, .55f);
				}
				silOk[j] = visible;
			}
			silFresh = false;
		} else if (m.getAddress() == "/nopose") {
			hayPose = false;
		} else if (m.getAddress() == "/euclides" && m.getNumArgs() >= 5) {
			int a = m.getArgAsInt(0);
			int b = m.getArgAsInt(1);
			int steps = m.getArgAsInt(2);
			int pulsos = m.getArgAsInt(3);
			if (steps > 0 && (int)m.getNumArgs() >= 4 + steps) {
				ritmo.assign(steps, 0);
				for (int i = 0; i < steps; i++)
					ritmo[i] = m.getArgAsInt(4 + i);
				paletaA = a;
				paletaB = b;
				ritmoSteps = steps;
				ritmoPulsos = pulsos;
				esperandoRespuesta = false;
				variacion = (variacion + 1) % 1000;
				construirSecuencia();
				enviarAPlugData();
			}
		}
	}
	if (hayPose && ofGetElapsedTimeMillis() - ultimoMensajeMs > 500) hayPose = false;
}

//--------------------------------------------------------------
void ofApp::aplicarControlCorporal() {
	const int NARIZ = 0, HOMBRO_I = 11, HOMBRO_D = 12, MUNECA_I = 15, MUNECA_D = 16;
	auto ok = [&](int i) { return pose[i].vis > 0.5f; };
	const float suav = 0.15f; // 0..1, más bajo = más suave pero con más retraso
	objApertura = 0; // si no se ven los tobillos, el pitch vuelve a neutro (el estado de agachado se mantiene)

	// 1) MODO según la posición horizontal de la nariz (con histéresis)
	if (ok(NARIZ)) {
		float x = pose[NARIZ].x;
		if (modo == 1) {
			if (x > 0.36f) modo = 2;
		} else if (modo == 2) {
			if (x < 0.30f)
				modo = 1;
			else if (x > 0.70f)
				modo = 3;
		} else if (modo == 3) {
			if (x < 0.64f) modo = 2;
		}
	}

	// Referencia de escala: los hombros
	if (!ok(HOMBRO_I) || !ok(HOMBRO_D)) return;
	float hy = (pose[HOMBRO_I].y + pose[HOMBRO_D].y) * 0.5f;
	float ancho = ofDist(pose[HOMBRO_I].x, pose[HOMBRO_I].y, pose[HOMBRO_D].x, pose[HOMBRO_D].y);
	if (ancho < 0.05f) return;

	// 2) ALTURA DE LAS MANOS -> parámetros del modo actual
	auto alturaMano = [&](int i) {
		return ofMap(pose[i].y, hy + 1.2f * ancho, hy - 1.6f * ancho, 0, 1, true);
	};
	if (ok(MUNECA_D)) sA += (alturaMano(MUNECA_D) - sA) * suav;
	if (ok(MUNECA_I)) sB += (alturaMano(MUNECA_I) - sB) * suav;

	if (modo == 1) {
		nivelModo1 = (int)round(sA * 4);
		velocidadModo1 = (int)round(sB * 4);
	} else if (modo == 2) {
		mutacionModo2 = (int)round(sA * 5);
		grillasModo2 = (int)round(ofMap(sB, 0, 1, 6, 35));
	} else {
		nivelModo3 = (int)round(sA * 2);
		tamanoModo3 = (int)round(sB * 4);
	}

	// 3) COLOR según la distancia entre las manos (con histéresis)
	if (ok(MUNECA_I) && ok(MUNECA_D)) {
		float d = ofDist(pose[MUNECA_I].x, pose[MUNECA_I].y, pose[MUNECA_D].x, pose[MUNECA_D].y) / ancho;
		const float h = 0.15f;
		int t = tonoObjetivo;
		if (t == 0) {
			if (d > 1.2f + h) t = 1;
		} else if (t == 1) {
			if (d < 1.2f - h)
				t = 0;
			else if (d > 2.6f + h)
				t = 2;
		} else if (t == 2) {
			if (d < 2.6f - h) t = 1;
		}
		if (t != tonoObjetivo) {
			tonoObjetivo = t;
			interpolacionColor = 0;
		}
	}

	// 4) EXTRAS DEL MODO 3: rotación por inclinación de hombros
	if (modo == 3) {
		const Punto & p1 = pose[HOMBRO_I].x < pose[HOMBRO_D].x ? pose[HOMBRO_I] : pose[HOMBRO_D];
		const Punto & p2 = pose[HOMBRO_I].x < pose[HOMBRO_D].x ? pose[HOMBRO_D] : pose[HOMBRO_I];
		float incl = ofRadToDeg(atan2(p2.y - p1.y, p2.x - p1.x));
		float objetivoRot = ofMap(incl, -20, 20, -2, 2, true);
		if (fabs(incl) < 3) objetivoRot = 0;
		direccionRotacion += (objetivoRot - direccionRotacion) * suav;
	}

	// 5) PIERNAS: agacharse -> volumen bajo, abrir las piernas -> pitch
	const int CADERA_I = 23, CADERA_D = 24, TOBILLO_I = 27, TOBILLO_D = 28;

	// Agacharse: distancia VERTICAL cadera-tobillo (promedio de las piernas visibles).
	// Es solo vertical a propósito: al abrir las piernas la distancia en diagonal crece y se confundiría con pararse.
	float sumaV = 0;
	int nLados = 0;
	if (ok(CADERA_I) && ok(TOBILLO_I)) {
		sumaV += fabs(pose[TOBILLO_I].y - pose[CADERA_I].y);
		nLados++;
	}
	if (ok(CADERA_D) && ok(TOBILLO_D)) {
		sumaV += fabs(pose[TOBILLO_D].y - pose[CADERA_D].y);
		nLados++;
	}
	if (nLados > 0) {
		// x e y están normalizados por separado: se pasa la vertical a las mismas unidades que x
		ratioAgachado = (sumaV / nLados / ASPECTO_CAMARA) / ancho;
		ratioAgachadoSuave = (ratioAgachadoSuave <= 0) ? ratioAgachado : ratioAgachadoSuave + (ratioAgachado - ratioAgachadoSuave) * 0.3f;
		const float uAgachar = ratioParado > 0 ? ratioParado * FRACCION_AGACHARSE : UMBRAL_AGACHARSE;
		const float uPararse = ratioParado > 0 ? ratioParado * FRACCION_PARARSE : UMBRAL_PARARSE;
		// Todo o nada, con histéresis
		if (!estaAgachado && ratioAgachadoSuave < uAgachar)
			estaAgachado = true;
		else if (estaAgachado && ratioAgachadoSuave > uPararse)
			estaAgachado = false;
	}

	// Abrir las piernas: distancia horizontal entre tobillos
	if (ok(TOBILLO_I) && ok(TOBILLO_D)) {
		ratioApertura = fabs(pose[TOBILLO_I].x - pose[TOBILLO_D].x) / ancho;
		objApertura = ofMap(ratioApertura, APERTURA_JUNTAS, APERTURA_ABIERTAS, 0, 1, true);
	}
}

//--------------------------------------------------------------
void ofApp::actualizarFxPiernas() {
	aperturaPiernas += (objApertura - aperturaPiernas) * 0.12f;
	enviarFxAPlugData();
}

//--------------------------------------------------------------
// /fx volumen semitonos   -> Plug Data. Solo se manda si algo cambió.
void ofApp::enviarFxAPlugData() {
	const float volumen = estaAgachado ? VOLUMEN_AGACHADO : VOLUMEN_PARADO;
	const float semitonos = ofClamp(aperturaPiernas, 0, 1) * PITCH_MAX_SEMITONOS;
	const uint64_t ahora = ofGetElapsedTimeMillis();
	const bool cambio = fabs(volumen - ultVolumenEnviado) >= 0.001f || fabs(semitonos - ultPitchEnviado) >= 0.05f;
	if (!cambio && ahora - ultimoEnvioFx < 1000) return; // si nada cambió, se reenvía 1 vez por segundo (Plug Data puede abrirse después)

	ofxOscMessage m;
	m.setAddress("/fx");
	m.addFloatArg(volumen);
	m.addFloatArg(semitonos);
	emisorPD.sendMessage(m, false);

	ultVolumenEnviado = volumen;
	ultPitchEnviado = semitonos;
	ultimoEnvioFx = ahora;
}

//--------------------------------------------------------------
void ofApp::dibujarDebug() {
	ofPushStyle();
	float w = 240, h = 180, x0 = 10, y0 = 10;

	ofFill();
	ofSetColor(0, 170);
	ofDrawRectangle(x0, y0, 360, h + 160);

	if (hayPose) {
		ofSetColor(0, 255, 120);
		for (int i = 0; i < N_LANDMARKS; i++) {
			if (pose[i].vis > 0.5f) ofDrawCircle(x0 + pose[i].x * w, y0 + pose[i].y * h, 2.5f);
		}
		ofSetColor(0, 200, 255); // muñeca 15 -> parámetro secundario
		if (pose[15].vis > 0.5f) ofDrawCircle(x0 + pose[15].x * w, y0 + pose[15].y * h, 6);
		ofSetColor(255, 220, 0); // muñeca 16 -> parámetro principal
		if (pose[16].vis > 0.5f) ofDrawCircle(x0 + pose[16].x * w, y0 + pose[16].y * h, 6);
	}

	ofSetColor(255);
	std::string s;
	s += std::string("cuerpo (O): ") + (controlCorporal ? "ON" : "OFF");
	s += std::string(" | pose: ") + (hayPose ? "si" : "no") + "\n";
	s += "modo: " + ofToString(modo) + " | tono: " + ofToString(tonoObjetivo)
		+ " | paleta sonora: " + ofToString(paletaSonora) + "\n";
	s += "A(16, amarillo): " + ofToString(sA, 2) + "  B(15, celeste): " + ofToString(sB, 2) + "\n";

	s += std::string("agachado: ") + (estaAgachado ? "SI" : "no") + " (crudo " + ofToString(ratioAgachado, 2) + ")"
		+ " | volumen " + ofToString(estaAgachado ? VOLUMEN_AGACHADO : VOLUMEN_PARADO, 2) + "\n";
	s += "parado: " + (ratioParado > 0 ? ofToString(ratioParado, 2) : std::string("sin calibrar")) + " (C = calibrar estando parado)\n";
	s += "piernas: " + ofToString(aperturaPiernas, 2) + " (crudo " + ofToString(ratioApertura, 2) + ")"
		+ " | pitch +" + ofToString(aperturaPiernas * PITCH_MAX_SEMITONOS, 1) + " st\n";

	std::string r;
	for (int v : ritmo)
		r += v ? "x" : ".";
	s += "paleta: " + ofToString(paletaA) + " + " + ofToString(paletaB)
		+ " | (" + ofToString(ritmoSteps) + "," + ofToString(ritmoPulsos) + ")\n";
	s += "ritmo: " + r + "\n";
	if (esperandoRespuesta) s += "python: esperando respuesta...\n";
	s += "H: ocultar este panel";

	ofDrawBitmapString(s, x0 + 6, y0 + h + 16);
	ofPopStyle();
}

//--------------------------------------------------------------
// Traduce el estado visual del patrón en {tonoA, tonoB, steps, pulsos}
void ofApp::calcularPropuestaSonora(std::array<int, 4> & p) {
	float densidad = 0, actividad = 0;
	int steps = 8;

	if (modo == 1) { // Seigaiha (olas) -> 8 pulsos
		steps = 8;
		densidad = nivelModo1 / 4.0f;
		actividad = velocidadModo1 / 4.0f;
	} else if (modo == 2) { // Ichimatsu/Sayagata (grilla) -> 16 pulsos
		steps = 16;
		densidad = mutacionModo2 / 5.0f;
		actividad = (grillasModo2 - 6) / 29.0f;
	} else { // Kikkou (hexágonos) -> 12 pulsos
		steps = 12;
		densidad = nivelModo3 / 2.0f;
		actividad = tamanoModo3 / 4.0f;
	}

	// Cantidad de eventos: de 2 a 75% de los pasos
	int pulsos = (int)round(ofMap(densidad, 0, 1, 2, steps * 0.75f));
	pulsos = ofClamp(pulsos, 1, steps);

	// Abanico de sonidos (circular, sobre los 27 de la carpeta):
	//  - el color elige el tercio de partida: 0..8, 9..17 o 18..26
	//  - la densidad mueve el punto de partida dentro de ese tercio
	//  - la actividad define el ancho del abanico: de 4 a 12 sonidos distintos
	int tercio = ofClamp(tonoObjetivo, 0, 2);
	int a = tercio * 9 + (int)round(densidad * 8); // 0..26
	int ancho = 3 + (int)round(actividad * 8); // 3..11
	int b = (a + ancho) % NUM_SONIDOS;

	p[0] = a + 1; // sonidos numerados de 1 a 27
	p[1] = b + 1;
	p[2] = steps;
	p[3] = pulsos;
}

//--------------------------------------------------------------
void ofApp::actualizarSonido() {
	uint64_t ahora = ofGetElapsedTimeMillis();

	// Paleta sonora: una por modo de dibujo. Se envía apenas cambia el modo
	// (sin esperar a Python) y se repite cada 2 s por si Plug Data se abrió después.
	paletaSonora = modo;
	if (paletaSonora != ultimaPaletaSonoraEnviada || ahora - ultimoEnvioPaletaSonora > 2000) {
		enviarPaletaSonoraAPlugData();
	}

	std::array<int, 4> propuesta;
	calcularPropuestaSonora(propuesta);

	// Si Python no respondió, se reintenta
	if (esperandoRespuesta && ahora - tEnvioPython > 1500) {
		ultimaEnviada.fill(-1);
		esperandoRespuesta = false;
	}

	// Se envía solo si la propuesta cambió y se mantuvo estable 400 ms
	if (propuesta != ultimaEnviada) {
		if (propuesta != pendiente) {
			pendiente = propuesta;
			tPendiente = ahora;
		} else if (ahora - tPendiente > 400) {
			enviarPaletaAPython(propuesta);
			ultimaEnviada = propuesta;
		}
	}

	// Reenvío periódico a Plug Data (por si se abrió después que OF)
	if (!ritmo.empty() && ahora - ultimoEnvioPD > 2000) enviarAPlugData();
}

//--------------------------------------------------------------
void ofApp::enviarPaletaAPython(const std::array<int, 4> & p) {
	ofxOscMessage m;
	m.setAddress("/paleta");
	for (int v : p)
		m.addIntArg(v);
	emisorPython.sendMessage(m, false);

	esperandoRespuesta = true;
	tEnvioPython = ofGetElapsedTimeMillis();
}

//--------------------------------------------------------------
// /paletaSonora N   (N = 1, 2 o 3, según el modo de dibujo)
void ofApp::enviarPaletaSonoraAPlugData() {
	ofxOscMessage m;
	m.setAddress("/paletaSonora");
	m.addIntArg(paletaSonora);
	emisorPD.sendMessage(m, false);

	ultimaPaletaSonoraEnviada = paletaSonora;
	ultimoEnvioPaletaSonora = ofGetElapsedTimeMillis();
}

//--------------------------------------------------------------
// Cada pulso con nota toma un sonido distinto del abanico [paletaA .. paletaB]
// (circular sobre 1..27). Se avanza con un paso "áureo" coprimo con el tamaño del
// abanico: se recorren todos los sonidos antes de repetir, pero salteados y no en
// orden. 'variacion' desplaza el punto de partida en cada ritmo nuevo.
void ofApp::construirSecuencia() {
	secuencia.assign(ritmo.size(), 0);

	int a = ofClamp(paletaA, 1, NUM_SONIDOS) - 1;
	int b = ofClamp(paletaB, 1, NUM_SONIDOS) - 1;
	int tam = ((b - a + NUM_SONIDOS) % NUM_SONIDOS) + 1; // sonidos en el abanico

	auto mcd = [](int x, int y) { while (y) { int t = x % y; x = y; y = t; } return x; };
	int paso = max(1, (int)round(tam * 0.618f));
	while (mcd(paso, tam) != 1)
		paso++;

	int golpe = variacion;
	for (size_t i = 0; i < ritmo.size(); i++) {
		if (ritmo[i]) {
			secuencia[i] = 1 + (a + (golpe * paso) % tam) % NUM_SONIDOS;
			golpe++;
		}
	}
}

//--------------------------------------------------------------
void ofApp::enviarAPlugData() {
	if (ritmo.empty()) return;

	if (secuencia.size() != ritmo.size()) construirSecuencia();

	// /paleta tonoA tonoB
	ofxOscMessage mp;
	mp.setAddress("/paleta");
	mp.addIntArg(paletaA);
	mp.addIntArg(paletaB);
	emisorPD.sendMessage(mp, false);

	// /ritmo steps pulsos p0 ... pN-1
	ofxOscMessage mr;
	mr.setAddress("/ritmo");
	mr.addIntArg(ritmoSteps);
	mr.addIntArg(ritmoPulsos);
	for (int v : ritmo)
		mr.addIntArg(v);
	emisorPD.sendMessage(mr, false);

	// /secuencia s0 ... sN-1   (0 = silencio, 1..27 = sonido)
	ofxOscMessage ms;
	ms.setAddress("/secuencia");
	for (int v : secuencia)
		ms.addIntArg(v);
	emisorPD.sendMessage(ms, false);

	ultimoEnvioPD = ofGetElapsedTimeMillis();
}

//--------------------------------------------------------------
// Silueta
void ofApp::dibujarSilueta() {
	// Cuerpo perdido: sin mensajes /pose durante 1 s (los /nopose se ignoran, como en el ejemplo)
	if (!silFresh && ofGetElapsedTimeMillis() - ultimoMensajeMs > 1000) silFresh = true;
	if (silFresh) {
		ofSetColor(255);
		fboFondo.draw(0, 0);
		return;
	}

	// Mismo rectángulo que skyRect del ejemplo (780 x 440 sobre 1280 x 720), pero centrado
	const float rw = ofGetWidth() * 780.f / 1280.f;
	const float rh = ofGetHeight() * 440.f / 720.f;
	const float rx = (ofGetWidth() - rw) * .5f;
	const float ry = (ofGetHeight() - rh) * .5f;

	std::array<glm::vec2, J_COUNT> sil;
	for (int j = 0; j < J_COUNT; ++j)
		sil[j] = { rx + silJoint[j].x * rw, ry + silJoint[j].y * rh };

	const float sw = glm::distance(sil[J_LSH], sil[J_RSH]); // ancho de hombros = escala del cuerpo

	silMesh.clear();
	silMesh.setMode(OF_PRIMITIVE_TRIANGLES);

	auto segOk = [&](const int * s) { return silOk[s[0]] && silOk[s[1]]; };

	// Solo cuerpo, sólido y sin aura
	for (const auto & s : kSeg)
		if (segOk(s)) silCapsule(silMesh, sil[s[0]], sil[s[1]], sw * .32f, colorSilueta);
	silTri3(silMesh, sil[J_LSH], sil[J_RSH], sil[J_RHIP], colorSilueta);
	silTri3(silMesh, sil[J_LSH], sil[J_RHIP], sil[J_LHIP], colorSilueta);
	silFan(silMesh, sil[J_NOSE].x, sil[J_NOSE].y, sw * .42f, colorSilueta, 16);

	// 1) Máscara de la silueta (solo importa el alfa)
	fboSilueta.begin();
	ofClear(0, 0, 0, 0);
	ofEnableAlphaBlending();
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	silMesh.draw();
	fboSilueta.end();

	// 2) Composición: resultado = fondo * (cian donde hay silueta, blanco donde no)
	ofPushStyle();
	ofSetColor(255);
	shaderMultiply.begin();
	shaderMultiply.setUniformTexture("tFondo", fboFondo.getTexture(), 0);
	shaderMultiply.setUniformTexture("tSil", fboSilueta.getTexture(), 1);
	shaderMultiply.setUniform2f("res", fboFondo.getWidth(), fboFondo.getHeight());
	shaderMultiply.setUniform3f("colSil", colorSilueta.r / 255.f, colorSilueta.g / 255.f, colorSilueta.b / 255.f);
	shaderMultiply.setUniform1f("flipY", 1.0f); // si la imagen sale dada vuelta, poné 0.0f
	ofDrawRectangle(0, 0, ofGetWidth(), ofGetHeight());
	shaderMultiply.end();
	ofPopStyle();
}