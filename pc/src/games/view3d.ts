// three.js view of a Scene: orbit camera, gizmo, picking. Only this file (and the tab) touches three.js.
// The model (model.ts) stays the source of truth: the view is rebuilt from it (rebuild) or patched (refreshObject).
import * as THREE from "three";
import { OrbitControls } from "three/examples/jsm/controls/OrbitControls.js";
import { TransformControls } from "three/examples/jsm/controls/TransformControls.js";
import { meshOf, type Scene, type SceneObject, type Vec3 } from "./model.ts";

export type GizmoMode = "translate" | "rotate" | "scale";

export interface ViewEvents {
  onSelect(name: string | null): void;
  /** the gizmo moved an object: the model has been updated */
  onTransform(obj: SceneObject): void;
  /** a face was clicked while the paint tool is on */
  onFace(obj: SceneObject, face: number): void;
}

const rad = THREE.MathUtils.degToRad;
const deg = THREE.MathUtils.radToDeg;

export class SceneView {
  private renderer: THREE.WebGLRenderer;
  private three = new THREE.Scene();
  private cam = new THREE.PerspectiveCamera(55, 1, 0.1, 500);
  private startCam = new THREE.PerspectiveCamera(60, 240 / 135, 0.2, 80);
  private helper: THREE.CameraHelper;
  private orbit: OrbitControls;
  private gizmo: TransformControls;
  private ambient = new THREE.AmbientLight(0xffffff, 1);
  private sun = new THREE.DirectionalLight(0xffffff, 1);
  private grid = new THREE.GridHelper(40, 40, 0x666b78, 0x3a3e49);
  private group = new THREE.Group();
  private byName = new Map<string, THREE.Mesh>();
  private selected: string | null = null;
  private dirty = true;
  private raf = 0;
  private ro: ResizeObserver;
  private fromStart = false;
  private paintMode = false;
  private disposed = false;
  private downAt: { x: number; y: number } | null = null;
  private scene!: Scene;
  readonly canvas: HTMLCanvasElement;
  private host: HTMLElement;
  private ev: ViewEvents;

  constructor(host: HTMLElement, ev: ViewEvents) {
    this.host = host;
    this.ev = ev;
    this.renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: false });
    this.renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    this.canvas = this.renderer.domElement;
    this.canvas.className = "g3-canvas";
    host.append(this.canvas);
    this.cam.position.set(8, 7, 12);
    this.three.add(this.ambient, this.sun, this.sun.target, this.grid, this.group);
    this.helper = new THREE.CameraHelper(this.startCam);
    this.three.add(this.helper);

    this.orbit = new OrbitControls(this.cam, this.canvas);
    this.orbit.enableDamping = false;
    this.orbit.addEventListener("change", () => this.invalidate());

    this.gizmo = new TransformControls(this.cam, this.canvas);
    this.gizmo.addEventListener("change", () => this.invalidate());
    this.gizmo.addEventListener("dragging-changed", (e) => {
      this.orbit.enabled = !(e as unknown as { value: boolean }).value;
    });
    this.gizmo.addEventListener("objectChange", () => this.gizmoMoved());
    this.three.add(this.gizmo.getHelper());

    this.canvas.addEventListener("pointerdown", (e) => (this.downAt = { x: e.clientX, y: e.clientY }));
    this.canvas.addEventListener("pointerup", (e) => this.click(e));

    this.ro = new ResizeObserver(() => this.resize());
    this.ro.observe(host);
    this.resize();
    const loop = () => {
      if (this.disposed) return;
      if (this.dirty) {
        this.dirty = false;
        this.draw();
      }
      this.raf = requestAnimationFrame(loop);
    };
    loop();
  }

  invalidate() {
    this.dirty = true;
  }

  private resize() {
    const w = Math.max(this.host.clientWidth, 10), h = Math.max(this.host.clientHeight, 10);
    this.renderer.setSize(w, h, false);
    this.canvas.style.width = "100%";
    this.canvas.style.height = "100%";
    this.cam.aspect = w / h;
    this.cam.updateProjectionMatrix();
    this.invalidate();
  }

  private draw() {
    const cam = this.fromStart ? this.startCam : this.cam;
    if (this.fromStart) {
      const w = this.host.clientWidth, h = this.host.clientHeight;
      this.startCam.aspect = w / Math.max(h, 1);
      this.startCam.updateProjectionMatrix();
    }
    this.helper.visible = !this.fromStart;
    this.grid.visible = !this.fromStart;
    this.gizmo.getHelper().visible = !this.fromStart && this.selected !== null;
    this.renderer.render(this.three, cam);
  }

  // ---- model -> view ----

  /** Rebuilds everything from the model (after adding/removing objects, loading a scene). */
  rebuild(scene: Scene) {
    this.scene = scene;
    this.gizmo.detach();
    for (const m of this.byName.values()) {
      m.geometry.dispose();
      (m.material as THREE.Material).dispose();
    }
    this.group.clear();
    this.byName.clear();
    for (const o of scene.objects) {
      const mesh = new THREE.Mesh(new THREE.BufferGeometry(), new THREE.MeshLambertMaterial({ vertexColors: true }));
      mesh.userData.name = o.name;
      this.group.add(mesh);
      this.byName.set(o.name, mesh);
      this.refreshObject(o);
    }
    this.refreshEnv();
    if (this.selected && this.byName.has(this.selected)) this.attach(this.selected);
    else this.select(null, false);
    this.invalidate();
  }

  /** Re-reads transform, colours and sidedness of one object (geometry too, cheap at these sizes). */
  refreshObject(o: SceneObject) {
    const mesh = this.byName.get(o.name);
    const md = meshOf(this.scene, o);
    if (!mesh || !md) return;
    const n = md.triangles.length / 3;
    const pos = new Float32Array(n * 9), col = new Float32Array(n * 9);
    for (let t = 0; t < n; t++) {
      const c = md.colors[t];
      // vertex colours are linear in three: convert the sRGB the device will show
      const r = srgbToLinear(((c >> 16) & 255) / 255), g = srgbToLinear(((c >> 8) & 255) / 255), b = srgbToLinear((c & 255) / 255);
      for (let k = 0; k < 3; k++) {
        const vi = md.triangles[t * 3 + k] * 3;
        pos.set([md.vertices[vi], md.vertices[vi + 1], md.vertices[vi + 2]], t * 9 + k * 3);
        col.set([r, g, b], t * 9 + k * 3);
      }
    }
    mesh.geometry.dispose();
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.BufferAttribute(pos, 3));
    g.setAttribute("color", new THREE.BufferAttribute(col, 3));
    g.computeVertexNormals(); // non-indexed: one normal per face = flat shading
    mesh.geometry = g;
    (mesh.material as THREE.MeshLambertMaterial).side = o.twoSided ? THREE.DoubleSide : THREE.FrontSide;
    mesh.rotation.order = "YXZ";
    this.applyTransform(mesh, o);
    this.invalidate();
  }

  private applyTransform(mesh: THREE.Mesh, o: SceneObject) {
    mesh.position.set(...o.pos);
    mesh.rotation.set(rad(o.rot[0]), rad(o.rot[1]), rad(o.rot[2]), "YXZ");
    mesh.scale.set(...o.scale);
  }

  /** Sky, fog, lights and the start-camera helper. */
  refreshEnv() {
    const e = this.scene.env;
    const sky = new THREE.Color().setRGB(((e.sky >> 16) & 255) / 255, ((e.sky >> 8) & 255) / 255, (e.sky & 255) / 255, THREE.SRGBColorSpace);
    this.three.background = sky;
    this.three.fog = e.fogOn ? new THREE.Fog(sky, e.fogNear, e.fogFar) : null;
    this.ambient.color.setRGB(((e.ambient >> 16) & 255) / 255, ((e.ambient >> 8) & 255) / 255, (e.ambient & 255) / 255, THREE.SRGBColorSpace);
    this.sun.color.setRGB(((e.lightColor >> 16) & 255) / 255, ((e.lightColor >> 8) & 255) / 255, (e.lightColor & 255) / 255, THREE.SRGBColorSpace);
    const [lx, ly, lz] = e.light;
    const len = Math.hypot(lx, ly, lz);
    this.sun.intensity = len > 0 ? 2.2 : 0;
    // the light travels along `light`: put the source opposite
    if (len > 0) this.sun.position.set((-lx / len) * 50, (-ly / len) * 50, (-lz / len) * 50);
    this.sun.target.position.set(0, 0, 0);
    this.refreshStartCamera();
  }

  refreshStartCamera() {
    const c = this.scene.camera;
    this.startCam.position.set(...c.pos);
    this.startCam.rotation.set(rad(c.pitch), rad(c.yaw), 0, "YXZ");
    this.startCam.fov = c.fov;
    this.startCam.near = c.near;
    this.startCam.far = Math.min(c.far, 200);
    this.startCam.aspect = 240 / 135;
    this.startCam.updateProjectionMatrix();
    this.startCam.updateMatrixWorld(true);
    this.helper.update();
    this.invalidate();
  }

  // ---- selection / gizmo ----

  private attach(name: string) {
    const m = this.byName.get(name);
    if (m) this.gizmo.attach(m);
  }

  select(name: string | null, notify = true) {
    this.selected = name;
    if (name && this.byName.has(name)) this.attach(name);
    else {
      this.gizmo.detach();
      this.selected = null;
    }
    if (notify) this.ev.onSelect(this.selected);
    this.invalidate();
  }

  setMode(mode: GizmoMode) {
    this.gizmo.setMode(mode);
    this.invalidate();
  }

  setSnap(on: boolean) {
    this.gizmo.setTranslationSnap(on ? 0.5 : null);
    this.gizmo.setRotationSnap(on ? rad(15) : null);
    this.gizmo.setScaleSnap(on ? 0.25 : null);
  }

  setPaintMode(on: boolean) {
    this.paintMode = on;
    this.gizmo.enabled = !on;
    this.gizmo.getHelper().visible = !on && this.selected !== null;
    this.canvas.style.cursor = on ? "crosshair" : "";
    this.invalidate();
  }

  private gizmoMoved() {
    const name = this.selected;
    const mesh = name ? this.byName.get(name) : null;
    const o = this.scene.objects.find((x) => x.name === name);
    if (!mesh || !o) return;
    o.pos = [round(mesh.position.x), round(mesh.position.y), round(mesh.position.z)];
    o.rot = [round(deg(mesh.rotation.x)), round(deg(mesh.rotation.y)), round(deg(mesh.rotation.z))];
    o.scale = [round(mesh.scale.x), round(mesh.scale.y), round(mesh.scale.z)];
    this.ev.onTransform(o);
  }

  private click(e: PointerEvent) {
    const d = this.downAt;
    this.downAt = null;
    if (!d || Math.hypot(e.clientX - d.x, e.clientY - d.y) > 4 || e.button !== 0) return; // a drag, not a click
    if (this.gizmo.dragging) return;
    const r = this.canvas.getBoundingClientRect();
    const ndc = new THREE.Vector2(((e.clientX - r.left) / r.width) * 2 - 1, -((e.clientY - r.top) / r.height) * 2 + 1);
    const ray = new THREE.Raycaster();
    ray.setFromCamera(ndc, this.fromStart ? this.startCam : this.cam);
    const hits = ray.intersectObjects([...this.byName.values()], false);
    const hit = hits[0];
    if (!hit) {
      if (!this.paintMode) this.select(null);
      return;
    }
    const name = hit.object.userData.name as string;
    const obj = this.scene.objects.find((o) => o.name === name);
    if (this.paintMode && obj && hit.faceIndex != null) {
      this.select(name);
      this.ev.onFace(obj, hit.faceIndex);
    } else this.select(name);
  }

  // ---- camera ----

  /** Frames the whole scene (or one object). */
  frame(name?: string) {
    const box = new THREE.Box3();
    if (name && this.byName.has(name)) box.setFromObject(this.byName.get(name)!);
    else for (const m of this.byName.values()) box.expandByObject(m);
    if (box.isEmpty()) box.set(new THREE.Vector3(-4, 0, -4), new THREE.Vector3(4, 2, 4));
    const c = box.getCenter(new THREE.Vector3());
    const r = Math.max(box.getSize(new THREE.Vector3()).length() / 2, 1.5);
    const dir = this.cam.position.clone().sub(this.orbit.target).normalize();
    this.orbit.target.copy(c);
    this.cam.position.copy(c.clone().add(dir.multiplyScalar(r * 2.4)));
    this.cam.near = Math.max(r / 500, 0.01);
    this.cam.far = Math.max(r * 100, 500);
    this.cam.updateProjectionMatrix();
    this.orbit.update();
    this.invalidate();
  }

  /** Orbit camera -> start camera values (position, yaw, pitch). */
  currentViewAsStart(): { pos: Vec3; yaw: number; pitch: number } {
    const dir = new THREE.Vector3();
    this.cam.getWorldDirection(dir);
    const pitch = deg(Math.asin(THREE.MathUtils.clamp(dir.y, -1, 1)));
    const yaw = deg(Math.atan2(-dir.x, -dir.z));
    const p = this.cam.position;
    return { pos: [round(p.x), round(p.y), round(p.z)], yaw: round(yaw), pitch: round(pitch) };
  }

  setFromStartCamera(on: boolean) {
    this.fromStart = on;
    this.invalidate();
  }

  dispose() {
    this.disposed = true;
    cancelAnimationFrame(this.raf);
    this.ro.disconnect();
    this.orbit.dispose();
    this.gizmo.dispose();
    for (const m of this.byName.values()) {
      m.geometry.dispose();
      (m.material as THREE.Material).dispose();
    }
    this.renderer.dispose();
    this.canvas.remove();
  }
}

function round(n: number): number {
  return Math.round(n * 1000) / 1000;
}
function srgbToLinear(c: number): number {
  return c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
}
