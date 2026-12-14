// Bike360 rear-radar scene: a soft "clay" street seen from above and behind the rider.
// World units are metres. The rider rides toward -Z; "behind" is +Z.
import * as THREE from "three";
import { RoundedBoxGeometry } from "three/examples/jsm/geometries/RoundedBoxGeometry.js";
import { RoomEnvironment } from "three/examples/jsm/environments/RoomEnvironment.js";

const C = {
  ground: "#d3ddf4", road: "#e3e9f8", bikeLane: "#c9d8fb", curb: "#f2f5fc", tile: "#bfd0f6",
  car: "#f5f7fc", glass: "#1a2433", tyre: "#2a303b", tail: "#ff3b30", head: "#fffaf0",
  blue: "#2f6bff", caution: "#ff9500", alert: "#ff3b30", lost: "#8f96a8", tree: "#eef2fb", cone: "#ff7a45",
};
const STATE_COLOR = { CLEAR: C.blue, CAUTION: C.caution, ALERT: C.alert, SENSOR_LOST: C.lost, WAITING: C.lost, OFFLINE: C.lost };

const BIKE_X = 2.25, BIKE_REAR = 0.8, SPEED = 5.5, LOOP = 84;
const CAR_LANE_X = 0.05, CAR_LEN = 4.5;

function mat(color, o = {}) {
  return new THREE.MeshStandardMaterial({ color, roughness: 0.42, metalness: 0.0, ...o });
}
function shadowed(m) { m.castShadow = true; m.receiveShadow = true; return m; }

// Top-view outline of a car, x = width, y = length (front is -y). Tapered nose, softer tail.
function carOutline(w, l, front, rear, taper = 0.1) {
  const s = new THREE.Shape(), hw = w / 2, hl = l / 2, tw = hw - taper;
  s.moveTo(-tw + front, -hl);
  s.lineTo(tw - front, -hl);
  s.quadraticCurveTo(tw, -hl, hw, -hl + front);
  s.lineTo(hw, hl - rear);
  s.quadraticCurveTo(hw, hl, hw - rear, hl);
  s.lineTo(-hw + rear, hl);
  s.quadraticCurveTo(-hw, hl, -hw, hl - rear);
  s.lineTo(-hw, -hl + front);
  s.quadraticCurveTo(-tw, -hl, -tw + front, -hl);
  return s;
}
function slab(shape, height, bevel) {
  const g = new THREE.ExtrudeGeometry(shape, { depth: height, bevelEnabled: true, bevelThickness: bevel, bevelSize: bevel, bevelSegments: 5, curveSegments: 14 });
  g.rotateX(-Math.PI / 2);   // extrude upward; shape +y becomes -z (the nose stays at -z after the flip below)
  g.rotateY(Math.PI);
  g.computeVertexNormals();
  return g;
}
let CONTACT_TEX = null;
function contactShadow(w, l, strength = 0.5) {
  if (!CONTACT_TEX) {
    const c = document.createElement("canvas"); c.width = c.height = 128;
    const x = c.getContext("2d"), g = x.createRadialGradient(64, 64, 8, 64, 64, 64);
    g.addColorStop(0, "rgba(40,55,100,1)"); g.addColorStop(0.55, "rgba(40,55,100,.55)"); g.addColorStop(1, "rgba(40,55,100,0)");
    x.fillStyle = g; x.fillRect(0, 0, 128, 128);
    CONTACT_TEX = new THREE.CanvasTexture(c);
  }
  const m = new THREE.Mesh(new THREE.PlaneGeometry(w, l), new THREE.MeshBasicMaterial({ map: CONTACT_TEX, transparent: true, opacity: strength, depthWrite: false }));
  m.rotation.x = -Math.PI / 2; m.position.y = 0.012; m.renderOrder = 1;
  return m;
}
const CAR_GEO = {};
function carGeometry() {
  if (CAR_GEO.body) return CAR_GEO;
  CAR_GEO.body = slab(carOutline(1.62, 4.2, 0.62, 0.42, 0.12), 0.42, 0.16);
  CAR_GEO.cabin = slab(carOutline(1.1, 1.95, 0.42, 0.36, 0.1), 0.2, 0.14);
  CAR_GEO.light = new RoundedBoxGeometry(0.5, 0.07, 0.06, 2, 0.03);
  CAR_GEO.tail = new RoundedBoxGeometry(1.3, 0.06, 0.05, 2, 0.025);
  CAR_GEO.mirror = new RoundedBoxGeometry(0.2, 0.08, 0.12, 2, 0.035);
  const t = new THREE.CylinderGeometry(0.33, 0.33, 0.22, 24); t.rotateZ(Math.PI / 2); CAR_GEO.tyre = t;
  return CAR_GEO;
}
const CAR_MAT = {};
function carMaterials() {
  if (CAR_MAT.body) return CAR_MAT;
  CAR_MAT.body = new THREE.MeshPhysicalMaterial({ color: C.car, roughness: 0.32, clearcoat: 0.7, clearcoatRoughness: 0.25 });
  CAR_MAT.glass = new THREE.MeshPhysicalMaterial({ color: C.glass, roughness: 0.08, metalness: 0.1, clearcoat: 1, clearcoatRoughness: 0.05 });
  CAR_MAT.tyre = mat(C.tyre, { roughness: 0.85 });
  CAR_MAT.tail = mat(C.tail, { emissive: C.tail, emissiveIntensity: 0.7 });
  return CAR_MAT;
}
function makeCar({ shadow = true } = {}) {
  const G = carGeometry(), M = carMaterials();
  const g = new THREE.Group();
  for (const [x, z] of [[-0.8, -1.32], [0.8, -1.32], [-0.8, 1.3], [0.8, 1.3]]) {
    const t = new THREE.Mesh(G.tyre, M.tyre); t.position.set(x, 0.33, z); g.add(t);
  }
  const body = new THREE.Mesh(G.body, M.body); body.position.y = 0.3; body.castShadow = body.receiveShadow = true;
  const cabin = new THREE.Mesh(G.cabin, M.glass); cabin.position.set(0, 0.86, 0.32); cabin.castShadow = true;
  const headMat = mat(C.head, { emissive: C.head, emissiveIntensity: 1.2 });
  const hl = new THREE.Mesh(G.light, headMat); hl.position.set(-0.5, 0.72, -2.2); hl.rotation.y = 0.12;
  const hr = new THREE.Mesh(G.light, headMat); hr.position.set(0.5, 0.72, -2.2); hr.rotation.y = -0.12;
  const tail = new THREE.Mesh(G.tail, M.tail); tail.position.set(0, 0.78, 2.18);
  const ml = new THREE.Mesh(G.mirror, M.body); ml.position.set(-0.9, 0.86, -0.72); ml.castShadow = true;
  const mr = ml.clone(); mr.position.x = 0.9;
  g.add(body, cabin, hl, hr, tail, ml, mr);
  if (shadow) g.add(contactShadow(2.5, 5.2, 0.55));
  g.userData.headMat = headMat;
  return g;
}

function makeRider() {
  const g = new THREE.Group();
  const white = mat("#ffffff", { roughness: 0.35 }), dark = mat("#3a4252", { roughness: 0.6 }), accent = mat(C.blue, { roughness: 0.3 });
  const wheelGeo = new THREE.TorusGeometry(0.34, 0.045, 10, 36); wheelGeo.rotateY(Math.PI / 2);
  for (const z of [-0.55, 0.55]) { const w = shadowed(new THREE.Mesh(wheelGeo, dark)); w.position.set(0, 0.36, z); g.add(w); }
  const tube = (a, b, r = 0.035, m = white) => {
    const v = new THREE.Vector3().subVectors(b, a), len = v.length();
    const t = shadowed(new THREE.Mesh(new THREE.CylinderGeometry(r, r, len, 10), m));
    t.position.copy(a).addScaledVector(v, 0.5);
    t.quaternion.setFromUnitVectors(new THREE.Vector3(0, 1, 0), v.normalize());
    g.add(t);
  };
  const V = (x, y, z) => new THREE.Vector3(x, y, z);
  tube(V(0, 0.36, 0.55), V(0, 0.42, 0.05)); tube(V(0, 0.42, 0.05), V(0, 0.82, 0.12)); tube(V(0, 0.82, 0.12), V(0, 0.84, -0.42));
  tube(V(0, 0.42, 0.05), V(0, 0.84, -0.42)); tube(V(0, 0.36, -0.55), V(0, 0.92, -0.45));
  tube(V(-0.24, 0.95, -0.45), V(0.24, 0.95, -0.45), 0.03, dark);
  // rider
  const torso = shadowed(new THREE.Mesh(new THREE.CapsuleGeometry(0.16, 0.4, 8, 16), white));
  torso.scale.set(1.3, 1, 0.85); torso.position.set(0, 1.16, -0.06); torso.rotation.x = -1.05; g.add(torso);
  const stripe = new THREE.Mesh(new THREE.CapsuleGeometry(0.162, 0.4, 8, 16, 1), accent);
  stripe.scale.set(0.35, 1.002, 0.86); stripe.position.copy(torso.position); stripe.rotation.copy(torso.rotation); g.add(stripe);
  const hips = shadowed(new THREE.Mesh(new THREE.SphereGeometry(0.16, 16, 12), dark)); hips.scale.set(1.2, 0.9, 1); hips.position.set(0, 0.98, 0.16); g.add(hips);
  tube(V(-0.12, 0.98, 0.14), V(-0.12, 0.62, -0.05), 0.065, dark); tube(V(0.12, 0.98, 0.14), V(0.12, 0.62, -0.05), 0.065, dark);
  tube(V(-0.21, 1.36, -0.3), V(-0.23, 0.98, -0.46), 0.045, white); tube(V(0.21, 1.36, -0.3), V(0.23, 0.98, -0.46), 0.045, white);
  const head = shadowed(new THREE.Mesh(new THREE.SphereGeometry(0.12, 20, 16), mat("#f1d7c4"))); head.position.set(0, 1.46, -0.47); g.add(head);
  const helmet = shadowed(new THREE.Mesh(new THREE.SphereGeometry(0.16, 24, 16, 0, Math.PI * 2, 0, Math.PI * 0.52), accent));
  helmet.scale.set(0.95, 0.85, 1.3); helmet.position.set(0, 1.5, -0.42); helmet.rotation.x = -0.35; g.add(helmet);
  const vent = new THREE.Mesh(new THREE.SphereGeometry(0.161, 24, 16, Math.PI * 0.47, Math.PI * 0.06, 0, Math.PI * 0.52), white);
  vent.scale.copy(helmet.scale); vent.position.copy(helmet.position); vent.rotation.copy(helmet.rotation); g.add(vent);
  // rear sensor unit with a status light
  const unit = shadowed(new THREE.Mesh(new RoundedBoxGeometry(0.16, 0.12, 0.1, 2, 0.03), mat("#ffffff")));
  unit.position.set(0, 0.86, BIKE_REAR - 0.05); g.add(unit);
  const ledMat = new THREE.MeshBasicMaterial({ color: C.blue });
  const led = new THREE.Mesh(new THREE.SphereGeometry(0.035, 10, 8), ledMat); led.position.set(0, 0.86, BIKE_REAR + 0.01); g.add(led);
  g.userData.ledMat = ledMat;
  return g;
}

function makeTree() {
  const g = new THREE.Group();
  const trunk = shadowed(new THREE.Mesh(new THREE.CylinderGeometry(0.08, 0.1, 1.2, 10), mat("#d8dff0")));
  trunk.position.y = 0.6;
  const crown = shadowed(new THREE.Mesh(new THREE.IcosahedronGeometry(0.85, 3), mat(C.tree, { roughness: 0.6 })));
  crown.position.y = 1.7; crown.scale.set(1, 1.1, 1);
  g.add(trunk, crown);
  return g;
}

function makeCone() {
  const g = new THREE.Group();
  const c = shadowed(new THREE.Mesh(new THREE.ConeGeometry(0.16, 0.48, 16), mat(C.cone, { roughness: 0.35 })));
  c.position.y = 0.26;
  const band = new THREE.Mesh(new THREE.CylinderGeometry(0.1, 0.12, 0.08, 16), mat("#ffffff")); band.position.y = 0.3;
  const base = shadowed(new THREE.Mesh(new RoundedBoxGeometry(0.4, 0.05, 0.4, 2, 0.02), mat(C.cone))); base.position.y = 0.025;
  g.add(c, band, base);
  return g;
}

export function create(canvas) {
  const renderer = new THREE.WebGLRenderer({ canvas, antialias: true, alpha: false });
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  renderer.toneMapping = THREE.NeutralToneMapping;
  renderer.toneMappingExposure = 1.0;

  const scene = new THREE.Scene();
  scene.background = new THREE.Color("#dde6f8");
  scene.fog = new THREE.Fog("#dde6f8", 30, 62);
  const pmrem = new THREE.PMREMGenerator(renderer);
  scene.environment = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
  scene.environmentIntensity = 0.55;

  scene.add(new THREE.HemisphereLight("#ffffff", "#aebde6", 1.1));
  const sun = new THREE.DirectionalLight("#ffffff", 2.0);
  sun.position.set(-7, 16, 5);
  sun.castShadow = true;
  sun.shadow.mapSize.set(1536, 1536);
  Object.assign(sun.shadow.camera, { left: -14, right: 14, top: 18, bottom: -18, near: 1, far: 50 });
  sun.shadow.radius = 6; sun.shadow.bias = -0.0005; sun.shadow.normalBias = 0.02;
  sun.target.position.set(0, 0, 2);
  scene.add(sun, sun.target);

  // static surfaces (uniform along Z so they never need to scroll)
  const plane = (w, d, color, x, y) => {
    const m = new THREE.Mesh(new THREE.PlaneGeometry(w, d), mat(color, { roughness: 0.9 }));
    m.rotation.x = -Math.PI / 2; m.position.set(x, y, 0); m.receiveShadow = true; scene.add(m); return m;
  };
  plane(200, 200, C.ground, 0, -0.01);
  plane(8.6, 200, C.road, -1.1, 0);
  plane(1.4, 200, C.bikeLane, 2.3, 0.004);
  const strip = (x, w, color, y = 0.008) => plane(w, 200, color, x, y);
  strip(1.6, 0.12, "#ffffff"); strip(3.0, 0.06, "#ffffff");
  for (const x of [3.1, -5.4]) {
    const curb = shadowed(new THREE.Mesh(new RoundedBoxGeometry(0.32, 0.16, 200, 2, 0.06), mat(C.curb)));
    curb.position.set(x, 0.08, 0); scene.add(curb);
  }

  // scrolling scenery
  const scroll = [];
  const addLoop = (obj, z) => { obj.position.z = z; obj.userData.loop = true; scene.add(obj); scroll.push(obj); return obj; };
  const dashGeo = new RoundedBoxGeometry(0.14, 0.01, 2.6, 1, 0.005), dashMat = mat("#ffffff", { roughness: 0.6 });
  for (let z = -LOOP / 2; z < LOOP / 2; z += 6) { const d = new THREE.Mesh(dashGeo, dashMat); d.position.set(-1.8, 0.01, 0); d.receiveShadow = true; addLoop(d, z); }
  // bike lane chevrons
  const chevGeo = new THREE.PlaneGeometry(0.5, 0.1);
  for (let z = -LOOP / 2; z < LOOP / 2; z += 12) {
    const g = new THREE.Group();
    for (const s of [-1, 1]) { const c = new THREE.Mesh(chevGeo, new THREE.MeshBasicMaterial({ color: "#ffffff", transparent: true, opacity: 0.8 })); c.rotation.x = -Math.PI / 2; c.rotation.z = s * 0.6; c.position.set(s * 0.18, 0.012, 0.15); g.add(c); }
    g.position.x = 2.3; addLoop(g, z);
  }
  const tileGeo = new RoundedBoxGeometry(2.5, 0.1, 5.5, 3, 0.05);
  const tileMat = mat(C.tile, { transparent: true, opacity: 0.75, roughness: 0.3 });
  const tileEdgeMat = mat("#ffffff", { roughness: 0.4 });
  const rand = (() => { let x = 7; return () => (x = (x * 16807) % 2147483647) / 2147483647; })();
  for (let z = -LOOP / 2, i = 0; z < LOOP / 2; z += 6, i++) {
    for (const side of [1, -1]) {
      const g = new THREE.Group();
      const t = new THREE.Mesh(tileGeo, tileMat); t.position.y = 0.05; t.receiveShadow = true; g.add(t);
      const e = new THREE.Mesh(new RoundedBoxGeometry(0.1, 0.12, 4.6, 1, 0.04), tileEdgeMat); e.position.set(side * 0.95, 0.07, 0); g.add(e);
      if (rand() < 0.62) { const car = makeCar(); car.position.y = 0.08; car.rotation.y = side > 0 ? 0 : Math.PI; car.scale.setScalar(0.96); g.add(car); }
      else if (rand() < 0.5) { const c = makeCone(); c.position.set(side * -0.5, 0.1, 1.6); g.add(c); }
      g.position.x = side > 0 ? 4.75 : -6.85;
      addLoop(g, z + (side < 0 ? 3 : 0));
    }
  }
  for (let z = -LOOP / 2; z < LOOP / 2; z += 12) { const t = makeTree(); t.position.x = 7.0; addLoop(t, z + 1.5); const u = makeTree(); u.position.x = -9.1; addLoop(u, z + 7.5); }

  // oncoming traffic
  const oncoming = [];
  for (const z of [-30, 6]) { const car = makeCar(); car.rotation.y = Math.PI; car.position.set(-3.6, 0, z); scene.add(car); oncoming.push(car); }

  // rider and approaching car
  const rider = makeRider(); rider.position.x = BIKE_X; scene.add(rider);
  const ringMat = new THREE.MeshBasicMaterial({ color: C.blue, transparent: true, opacity: 0.35, depthWrite: false });
  const ring = new THREE.Mesh(new THREE.RingGeometry(0.75, 0.95, 48), ringMat); ring.rotation.x = -Math.PI / 2; ring.position.set(BIKE_X, 0.02, 0); scene.add(ring);
  const car = makeCar(); car.position.set(CAR_LANE_X, 0, 45); scene.add(car);
  const haloMat = new THREE.MeshBasicMaterial({ color: C.blue, transparent: true, opacity: 0.35, depthWrite: false });
  {
    const c = document.createElement("canvas"); c.width = c.height = 128;
    const x = c.getContext("2d"), g = x.createRadialGradient(64, 64, 4, 64, 64, 64);
    g.addColorStop(0, "rgba(255,255,255,1)"); g.addColorStop(0.5, "rgba(255,255,255,.6)"); g.addColorStop(1, "rgba(255,255,255,0)");
    x.setTransform(1, 0, 0, 1, 0, 0); x.fillStyle = g; x.fillRect(0, 0, 128, 128);
    haloMat.map = new THREE.CanvasTexture(c);
  }
  const halo = new THREE.Mesh(new THREE.PlaneGeometry(3.6, 6.6), haloMat);
  halo.rotation.x = -Math.PI / 2; halo.position.y = 0.014; halo.renderOrder = 1; car.add(halo);

  // sensor field behind the rider: one sector, shaded in a shader so it fades with distance,
  // brightens the zone the car is in, and sends a soft radar ping outward.
  const HALF = THREE.MathUtils.degToRad(26), FAN_R = 4.5;
  const fan = new THREE.Group(); fan.position.set(BIKE_X, 0.02, BIKE_REAR); fan.rotation.x = -Math.PI / 2; scene.add(fan);
  const fanU = { uColor: { value: new THREE.Color(C.blue) }, uAlert: { value: 1.5 }, uCaution: { value: 3 }, uTime: { value: 0 },
                 uHot: { value: 0 }, uLive: { value: 1 }, uHalf: { value: HALF } };
  const fanMesh = new THREE.Mesh(new THREE.RingGeometry(0.001, FAN_R, 64, 24, -Math.PI / 2 - HALF, HALF * 2), new THREE.ShaderMaterial({
    uniforms: fanU, transparent: true, depthWrite: false,
    vertexShader: `varying vec2 vP; void main(){ vP = position.xy; gl_Position = projectionMatrix * modelViewMatrix * vec4(position,1.0); }`,
    fragmentShader: `
      uniform vec3 uColor; uniform float uAlert, uCaution, uTime, uHot, uLive, uHalf; varying vec2 vP;
      void main(){
        float r = length(vP), a = abs(atan(vP.x, -vP.y));
        float edge = smoothstep(uHalf, uHalf - 0.12, a);
        float base = mix(0.34, 0.05, smoothstep(0.0, ${FAN_R.toFixed(1)}, r));
        float zoneA = step(r, uAlert) * (0.10 + 0.32 * uHot);
        float ping = fract(uTime * 0.55);
        float wave = exp(-pow((r - ping * ${FAN_R.toFixed(1)}) * 5.0, 2.0)) * (1.0 - ping) * 0.35 * uLive;
        gl_FragColor = vec4(uColor, (base + zoneA + wave) * edge);
      }`,
  }));
  fanMesh.renderOrder = 2; fan.add(fanMesh);
  const arcMat = new THREE.MeshBasicMaterial({ color: "#ffffff", transparent: true, opacity: 0.85, depthWrite: false });
  const arcGeo = r => new THREE.RingGeometry(r - 0.02, r + 0.02, 64, 1, -Math.PI / 2 - HALF, HALF * 2);
  const arcs = [1.5, 3, FAN_R].map(r => { const a = new THREE.Mesh(arcGeo(r), arcMat); a.position.z = 0.001; a.renderOrder = 3; fan.add(a); return a; });
  // distance labels at the outer end of each arc
  function label(text) {
    const c = document.createElement("canvas"); c.width = 160; c.height = 64;
    const x = c.getContext("2d");
    x.font = "600 34px -apple-system, system-ui, sans-serif"; x.fillStyle = "#5b6b94"; x.textBaseline = "middle"; x.fillText(text, 6, 34);
    const tex = new THREE.CanvasTexture(c); tex.anisotropy = 4;
    const m = new THREE.Mesh(new THREE.PlaneGeometry(0.8, 0.32), new THREE.MeshBasicMaterial({ map: tex, transparent: true, depthWrite: false }));
    m.renderOrder = 3; return m;
  }
  const arcLabels = [];
  function placeLabels(radii) {
    arcLabels.forEach(l => fan.remove(l)); arcLabels.length = 0;
    for (const r of radii) {
      const l = label(`${+r.toFixed(1)} m`), ang = -Math.PI / 2 - HALF - 0.04;
      l.position.set(Math.cos(ang) * r - 0.3, Math.sin(ang) * r, 0.14);
      fan.add(l); arcLabels.push(l);
    }
  }
  placeLabels([1.5, 3]);
  let zoneR = { a: 1.5, c: 3 };

  // dotted line from the sensor to the car
  const DOTS = 40;
  const dotMat = new THREE.MeshBasicMaterial({ color: C.blue, transparent: true, opacity: 0.95, depthWrite: false });
  const dots = new THREE.InstancedMesh(new THREE.CircleGeometry(0.06, 12), dotMat, DOTS);
  dots.renderOrder = 3; scene.add(dots);
  const m4 = new THREE.Matrix4(), q = new THREE.Quaternion().setFromEuler(new THREE.Euler(-Math.PI / 2, 0, 0));

  // camera
  const camera = new THREE.PerspectiveCamera(30, 1, 0.5, 200);
  const views = {
    chase: { pos: new THREE.Vector3(-2.6, 25, 18), look: new THREE.Vector3(1.4, 0, 2.6) },
    top: { pos: new THREE.Vector3(1.4, 38, 4.5), look: new THREE.Vector3(1.4, 0, 1.6) },
  };
  let view = "chase";
  const camPos = views.chase.pos.clone(), camLook = views.chase.look.clone();

  function resize() {
    const w = canvas.clientWidth, h = canvas.clientHeight;
    if (!w || !h) return;
    renderer.setSize(w, h, false);
    camera.aspect = w / h;
    // keep the street width in frame on narrow phones
    camera.fov = w / h < 0.6 ? 34 : w / h < 1 ? 30 : 24;
    camera.updateProjectionMatrix();
  }
  window.addEventListener("resize", resize);
  resize();

  const input = { state: "OFFLINE", range: null, alert_m: 1.5, caution_m: 3, closing: 0 };
  let carZ = 45, carX = CAR_LANE_X, last = performance.now(), t = 0;
  const color = new THREE.Color(C.blue), target = new THREE.Color();
  const tmp = new THREE.Vector3();
  const out = { car: { x: 0, y: 0, visible: false }, rider: { x: 0, y: 0 } };

  function project(v) {
    tmp.copy(v).project(camera);
    return { x: (tmp.x + 1) / 2 * canvas.clientWidth, y: (1 - tmp.y) / 2 * canvas.clientHeight, visible: tmp.z < 1 };
  }

  function frame() {
    const now = performance.now(), dt = Math.min(0.05, (now - last) / 1000); last = now; t += dt;
    const st = input.state, live = st === "CLEAR" || st === "CAUTION" || st === "ALERT";
    const moving = st !== "OFFLINE";

    // scenery
    const v = moving ? SPEED : SPEED * 0.3;
    for (const o of scroll) { o.position.z += v * dt; if (o.position.z > LOOP / 2) o.position.z -= LOOP; }
    for (const o of oncoming) { o.position.z += (v + 11) * dt; if (o.position.z > 40) o.position.z -= 80; }
    rider.position.y = Math.sin(t * 9) * 0.008;

    // approaching car
    const range = live ? input.range : null;
    let wantZ = 45, wantX = CAR_LANE_X;
    if (range != null) {
      wantZ = BIKE_REAR + range + CAR_LEN / 2;
      const k = THREE.MathUtils.clamp((range - input.alert_m) / Math.max(0.1, input.caution_m - input.alert_m), 0, 1);
      wantX = THREE.MathUtils.lerp(0.75, CAR_LANE_X, k);   // drifts toward the bike lane when it gets close
    }
    const ease = 1 - Math.exp(-dt * (range != null ? 10 : 2.5));
    carZ += (wantZ - carZ) * ease; carX += (wantX - carX) * ease;
    car.position.set(carX, 0, carZ);
    car.userData.headMat.emissiveIntensity = 1.2 + (st === "ALERT" ? Math.sin(t * 20) * 0.6 : 0);

    // colours follow the state
    target.set(STATE_COLOR[st] || C.lost);
    color.lerp(target, 1 - Math.exp(-dt * 10));
    for (const m of [dotMat, ringMat, haloMat]) m.color.copy(color);
    fanU.uColor.value.copy(color);
    fanU.uTime.value = t;
    fanU.uLive.value = live || st === "WAITING" ? 1 : 0;
    fanU.uHot.value = st === "ALERT" ? 0.6 + 0.4 * Math.sin(t * 16) : 0;
    haloMat.opacity = st === "ALERT" ? 0.75 + 0.25 * Math.sin(t * 16) : 0.6;
    rider.userData.ledMat.color.copy(color);
    ring.scale.setScalar(1 + ((t * 0.8) % 1) * 0.6);
    ringMat.opacity = 0.4 * (1 - ((t * 0.8) % 1));
    arcMat.opacity = st === "SENSOR_LOST" || st === "OFFLINE" ? 0.35 : 0.85;
    if (Math.abs(zoneR.a - input.alert_m) > 0.01 || Math.abs(zoneR.c - input.caution_m) > 0.01) {
      zoneR = { a: input.alert_m, c: input.caution_m };
      fanU.uAlert.value = zoneR.a; fanU.uCaution.value = zoneR.c;
      [zoneR.a, zoneR.c, FAN_R].forEach((r, i) => { arcs[i].geometry.dispose(); arcs[i].geometry = arcGeo(r); });
      placeLabels([zoneR.a, zoneR.c]);
    }

    // dots from the sensor to the car's nose
    const visibleCar = range != null && carZ < 16;
    let n = 0;
    if (visibleCar) {
      const a = new THREE.Vector3(BIKE_X, 0.03, BIKE_REAR + 0.15), b = new THREE.Vector3(carX + 0.2, 0.03, carZ - CAR_LEN / 2 - 0.1);
      const len = a.distanceTo(b), step = 0.22, off = (t * 1.6) % step;
      for (let d = off; d < len && n < DOTS; d += step, n++) {
        tmp.lerpVectors(a, b, d / len);
        m4.compose(tmp, q, new THREE.Vector3(1, 1, 1)); dots.setMatrixAt(n, m4);
      }
    }
    dots.count = n; dots.instanceMatrix.needsUpdate = true;

    // camera
    camPos.lerp(views[view].pos, 1 - Math.exp(-dt * 3));
    camLook.lerp(views[view].look, 1 - Math.exp(-dt * 3));
    camera.position.copy(camPos); camera.lookAt(camLook);

    renderer.render(scene, camera);

    out.car = visibleCar ? project(new THREE.Vector3(carX, 1.7, carZ - 0.6)) : { visible: false };
    out.rider = project(new THREE.Vector3(BIKE_X, 1.9, -0.3));
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);

  return {
    set(o) { Object.assign(input, o); },
    toggleView() { view = view === "chase" ? "top" : "chase"; return view; },
    labels: out,
  };
}
