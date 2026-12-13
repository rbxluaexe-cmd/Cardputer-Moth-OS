//! Editor scene JSON -> binary `.j3d` (JX3D v1, see firmware/components/jx_3d/include/jx_3d.h; the C++ writer
//! firmware/components/jx_3d/src/g3d_build.cpp is the reference). Identical meshes (same vertices, same triangles,
//! same RGB565 colours) are written once and shared. Euler angles use jx_3d's quat_euler (yaw*pitch*roll, f32).
//!
//! The device limits (triangles, memory, objects) are enforced in the editor; this file only refuses what the
//! format itself cannot hold.

use serde::Deserialize;
use std::collections::HashMap;

pub const NONE: u16 = 0xFFFF;
pub const OBJ_TWO_SIDED: u16 = 4;

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct EnvJ {
    sky: u32,
    ambient: u32,
    light_color: u32,
    light: [f64; 3],
    fog_on: bool,
    fog_near: f64,
    fog_far: f64,
}

#[derive(Deserialize)]
struct CamJ {
    pos: [f64; 3],
    yaw: f64,
    pitch: f64,
    fov: f64,
    near: f64,
    far: f64,
}

#[derive(Deserialize)]
struct MeshJ {
    name: String,
    vertices: Vec<f64>,
    triangles: Vec<u32>,
    colors: Vec<u32>,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct ObjJ {
    name: String,
    /// mesh name; empty = an invisible marker
    #[serde(default)]
    mesh: String,
    pos: [f64; 3],
    rot: [f64; 3],
    scale: [f64; 3],
    #[serde(default)]
    tags: Vec<String>,
    #[serde(default)]
    two_sided: bool,
}

#[derive(Deserialize)]
struct SceneJ {
    env: EnvJ,
    camera: CamJ,
    meshes: Vec<MeshJ>,
    objects: Vec<ObjJ>,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Quat {
    pub x: f32,
    pub y: f32,
    pub z: f32,
    pub w: f32,
}

fn qmul(a: Quat, b: Quat) -> Quat {
    Quat {
        x: a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        y: a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        z: a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        w: a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    }
}

/// Same as jx::g3d::quat_euler(yaw, pitch, roll): radians, q = yaw(Y) * pitch(X) * roll(Z).
pub fn quat_euler(yaw: f32, pitch: f32, roll: f32) -> Quat {
    let qy = Quat { x: 0.0, y: (yaw * 0.5).sin(), z: 0.0, w: (yaw * 0.5).cos() };
    let qx = Quat { x: (pitch * 0.5).sin(), y: 0.0, z: 0.0, w: (pitch * 0.5).cos() };
    let qz = Quat { x: 0.0, y: 0.0, z: (roll * 0.5).sin(), w: (roll * 0.5).cos() };
    qmul(qmul(qy, qx), qz)
}

/// Editor rotation [pitch, yaw, roll] in degrees -> quaternion.
pub fn quat_from_degrees(rot: [f64; 3]) -> Quat {
    let r = |d: f64| (d * std::f64::consts::PI / 180.0) as f32;
    quat_euler(r(rot[1]), r(rot[0]), r(rot[2]))
}

pub fn rgb565(c: u32) -> u16 {
    let (r, g, b) = ((c >> 16) & 255, (c >> 8) & 255, c & 255);
    (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)) as u16
}

/// Memory jx_3d allocates for a scene block (Scene::load: 12 B/vertex, 8 B/triangle, 32 B/mesh, 52 B/object,
/// string pool + 1, 2 B/tag, every part aligned to 8).
pub fn scene_memory(meshes: usize, verts: usize, tris: usize, objects: usize, tags: usize, pool: usize) -> usize {
    let a8 = |n: usize| (n + 7) & !7;
    let o_v = a8(meshes * 32);
    let o_obj = a8(o_v + verts * 12);
    let o_tri = a8(o_obj + objects * 52);
    let o_tag = a8(o_tri + tris * 8);
    let o_str = a8(o_tag + tags * 2);
    a8(o_str + pool + 1)
}

struct Put(Vec<u8>);
impl Put {
    fn u16(&mut self, v: u16) {
        self.0.extend_from_slice(&v.to_le_bytes());
    }
    fn u32(&mut self, v: u32) {
        self.0.extend_from_slice(&v.to_le_bytes());
    }
    fn f32(&mut self, v: f32) {
        self.0.extend_from_slice(&v.to_le_bytes());
    }
    fn begin(&mut self, id: &[u8; 4]) -> usize {
        self.0.extend_from_slice(id);
        self.u32(0);
        self.0.len()
    }
    fn end(&mut self, start: usize) {
        let n = (self.0.len() - start) as u32;
        self.0[start - 4..start].copy_from_slice(&n.to_le_bytes());
        while self.0.len() & 3 != 0 {
            self.0.push(0);
        }
    }
}

fn fin(v: f64, what: &str) -> Result<f32, String> {
    let f = v as f32;
    if f.is_finite() {
        Ok(f)
    } else {
        Err(format!("{what} is not a finite number"))
    }
}

#[allow(dead_code)]
pub struct Exported {
    pub bytes: Vec<u8>,
    pub meshes: usize,
    pub objects: usize,
    pub tags: usize,
    /// what jx_3d allocates for this scene on the device
    pub memory: usize,
}

pub fn export_json(json: &str) -> Result<Exported, String> {
    let s: SceneJ = serde_json::from_str(json).map_err(|e| format!("Bad scene: {e}"))?;
    export(&s)
}

fn export(s: &SceneJ) -> Result<Exported, String> {
    if s.objects.len() > 4096 {
        return Err("Too many objects".into());
    }
    // meshes: dedupe by content after the colour conversion
    type Key = (Vec<u32>, Vec<u16>);
    let mut by_key: HashMap<Key, u16> = HashMap::new();
    let mut by_name: HashMap<&str, u16> = HashMap::new();
    struct M {
        name: String,
        v: Vec<f32>,
        t: Vec<[u16; 4]>,
    }
    let mut meshes: Vec<M> = Vec::new();
    for m in &s.meshes {
        if m.vertices.is_empty() || m.vertices.len() % 3 != 0 || m.vertices.len() / 3 > 65535 {
            return Err(format!("Mesh {}: bad vertex count", m.name));
        }
        if m.triangles.is_empty() || m.triangles.len() % 3 != 0 || m.triangles.len() / 3 > 65535 || m.colors.len() != m.triangles.len() / 3 {
            return Err(format!("Mesh {}: bad triangle list", m.name));
        }
        let nv = m.vertices.len() / 3;
        let v: Vec<f32> = m.vertices.iter().map(|&x| fin(x, "a vertex")).collect::<Result<_, _>>()?;
        let mut t = Vec::with_capacity(m.colors.len());
        for (i, c) in m.colors.iter().enumerate() {
            let ix = [m.triangles[i * 3], m.triangles[i * 3 + 1], m.triangles[i * 3 + 2]];
            if ix.iter().any(|&k| k as usize >= nv) {
                return Err(format!("Mesh {}: a triangle uses a vertex that does not exist", m.name));
            }
            t.push([ix[0] as u16, ix[1] as u16, ix[2] as u16, rgb565(*c)]);
        }
        let key: Key = (v.iter().map(|f| f.to_bits()).collect(), t.iter().flatten().copied().collect());
        let id = match by_key.get(&key) {
            Some(&id) => id,
            None => {
                if m.name.len() > 63 {
                    return Err("A mesh name is longer than 63 bytes".into());
                }
                let id = meshes.len() as u16;
                meshes.push(M { name: m.name.clone(), v, t });
                by_key.insert(key, id);
                id
            }
        };
        by_name.insert(m.name.as_str(), id);
    }
    if meshes.len() > 1024 {
        return Err("Too many different meshes (the file holds 1024)".into());
    }
    // tags in order of first use
    let mut tag_names: Vec<&str> = Vec::new();
    for o in &s.objects {
        for t in &o.tags {
            if t.is_empty() || t.len() > 63 {
                return Err(format!("Bad tag name \"{t}\""));
            }
            if !tag_names.contains(&t.as_str()) {
                tag_names.push(t);
            }
        }
    }
    if tag_names.len() > 32 {
        return Err(format!("This scene uses {} different tags; the device allows 32", tag_names.len()));
    }
    // string pool (deduplicated), order: meshes, objects, tags like the C++ writer
    let mut pool: Vec<u8> = Vec::new();
    let mut at: HashMap<String, u16> = HashMap::new();
    let mut str_off = |st: &str| -> Result<u16, String> {
        if st.is_empty() {
            return Ok(NONE);
        }
        if st.len() > 63 {
            return Err(format!("The name \"{st}\" is longer than 63 bytes"));
        }
        if let Some(&o) = at.get(st) {
            return Ok(o);
        }
        if pool.len() + st.len() + 1 >= 0xFFFF {
            return Err("Too many names".into());
        }
        let o = pool.len() as u16;
        pool.extend_from_slice(st.as_bytes());
        pool.push(0);
        at.insert(st.to_string(), o);
        Ok(o)
    };
    let mesh_names: Vec<u16> = meshes.iter().map(|m| str_off(&m.name)).collect::<Result<_, _>>()?;
    let obj_names: Vec<u16> = s.objects.iter().map(|o| str_off(&o.name)).collect::<Result<_, _>>()?;
    let tag_offs: Vec<u16> = tag_names.iter().map(|t| str_off(t)).collect::<Result<_, _>>()?;

    let nv: usize = meshes.iter().map(|m| m.v.len() / 3).sum();
    let nt: usize = meshes.iter().map(|m| m.t.len()).sum();
    if nv > 262144 || nt > 262144 {
        return Err("The scene is too large".into());
    }
    let e = &s.env;
    if e.fog_on && !(e.fog_near < e.fog_far) {
        return Err("Fog near must be smaller than fog far".into());
    }
    let c = &s.camera;
    if !(c.near > 0.0 && c.far > c.near && c.far / c.near <= 100000.0 && (10.0..=160.0).contains(&c.fov)) {
        return Err("Camera: field of view must be 10 to 160 degrees and far > near > 0 (far/near at most 100000)".into());
    }

    let mut o = Put(Vec::new());
    o.0.extend_from_slice(b"JX3D");
    o.u16(1);
    o.u16(32);
    o.u32(0);
    o.u32(0);
    o.u16(meshes.len() as u16);
    o.u16(s.objects.len() as u16);
    o.u32(nv as u32);
    o.u32(nt as u32);
    o.u16(pool.len() as u16);
    o.u16(tag_names.len() as u16);
    if !pool.is_empty() {
        let st = o.begin(b"STRS");
        o.0.extend_from_slice(&pool);
        o.end(st);
    }
    if !tag_offs.is_empty() {
        let st = o.begin(b"TAGS");
        for &t in &tag_offs {
            o.u16(t);
        }
        o.end(st);
    }
    {
        let st = o.begin(b"ENVR");
        o.u32(e.sky & 0xFFFFFF);
        o.u32(e.ambient & 0xFFFFFF);
        o.u32(e.light_color & 0xFFFFFF);
        for k in 0..3 {
            o.f32(fin(e.light[k], "the light direction")?);
        }
        o.u32(e.fog_on as u32);
        o.f32(fin(e.fog_near, "fog near")?);
        o.f32(fin(e.fog_far, "fog far")?);
        o.u32(0);
        o.end(st);
    }
    {
        let st = o.begin(b"CAMR");
        for k in 0..3 {
            o.f32(fin(c.pos[k], "the camera position")?);
        }
        let q = quat_from_degrees([c.pitch, c.yaw, 0.0]);
        for v in [q.x, q.y, q.z, q.w] {
            o.f32(v);
        }
        o.f32(fin(c.fov, "fov")?);
        o.f32(fin(c.near, "near")?);
        o.f32(fin(c.far, "far")?);
        o.end(st);
    }
    for (i, m) in meshes.iter().enumerate() {
        let st = o.begin(b"MESH");
        o.u16((m.v.len() / 3) as u16);
        o.u16(m.t.len() as u16);
        o.u16(mesh_names[i]);
        o.u16(0);
        for &f in &m.v {
            o.f32(f);
        }
        for t in &m.t {
            for &x in t {
                o.u16(x);
            }
        }
        o.end(st);
    }
    if !s.objects.is_empty() {
        let st = o.begin(b"OBJS");
        for (i, ob) in s.objects.iter().enumerate() {
            let mesh = if ob.mesh.is_empty() {
                NONE
            } else {
                *by_name.get(ob.mesh.as_str()).ok_or_else(|| format!("Object {} uses a mesh that does not exist", ob.name))?
            };
            let mut mask = 0u32;
            for t in &ob.tags {
                mask |= 1 << tag_names.iter().position(|x| x == t).unwrap();
            }
            o.u16(mesh);
            o.u16(if ob.two_sided { OBJ_TWO_SIDED } else { 0 });
            o.u32(mask);
            for k in 0..3 {
                o.f32(fin(ob.pos[k], "an object position")?);
            }
            let q = quat_from_degrees(ob.rot);
            for v in [q.x, q.y, q.z, q.w] {
                o.f32(v);
            }
            for k in 0..3 {
                o.f32(fin(ob.scale[k], "an object scale")?);
            }
            o.u16(obj_names[i]);
            o.u16(0);
        }
        o.end(st);
    }
    let len = o.0.len() as u32;
    o.0[8..12].copy_from_slice(&len.to_le_bytes());
    let crc = crc32fast::hash(&o.0[32..]);
    o.0[12..16].copy_from_slice(&crc.to_le_bytes());
    Ok(Exported {
        memory: scene_memory(meshes.len(), nv, nt, s.objects.len(), tag_names.len(), pool.len()),
        meshes: meshes.len(),
        objects: s.objects.len(),
        tags: tag_names.len(),
        bytes: o.0,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn cube_mesh(name: &str, color: u32) -> serde_json::Value {
        let mut v = vec![];
        for y in [0.0, 1.0] {
            for z in [-0.5, 0.5] {
                for x in [-0.5, 0.5] {
                    v.extend([x, y, z]);
                }
            }
        }
        json!({"name": name, "vertices": v, "triangles": [0,1,3, 0,3,2, 4,6,7, 4,7,5], "colors": [color,color,color,color]})
    }

    fn scene(meshes: Vec<serde_json::Value>, objects: Vec<serde_json::Value>) -> String {
        json!({
            "version": 1, "name": "main",
            "env": {"sky": 0x87b4e8, "ambient": 0x505860, "lightColor": 0xffffff, "light": [-0.4, -1.0, -0.3], "fogOn": true, "fogNear": 30.0, "fogFar": 70.0},
            "camera": {"pos": [0.0, 3.0, 8.0], "yaw": 0.0, "pitch": -15.0, "fov": 60.0, "near": 0.2, "far": 80.0},
            "meshes": meshes, "objects": objects
        })
        .to_string()
    }
    fn obj(name: &str, mesh: &str) -> serde_json::Value {
        json!({"name": name, "mesh": mesh, "pos": [1.0, 2.0, 3.0], "rot": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0], "color": 0, "tags": [], "twoSided": false})
    }
    fn u16at(b: &[u8], i: usize) -> u16 {
        u16::from_le_bytes([b[i], b[i + 1]])
    }
    fn u32at(b: &[u8], i: usize) -> u32 {
        u32::from_le_bytes([b[i], b[i + 1], b[i + 2], b[i + 3]])
    }

    #[test]
    fn header_and_crc() {
        let j = scene(vec![cube_mesh("a", 0xff0000)], vec![obj("a", "a")]);
        let e = export_json(&j).unwrap();
        let b = &e.bytes;
        assert_eq!(&b[..4], b"JX3D");
        assert_eq!(u16at(b, 4), 1);
        assert_eq!(u16at(b, 6), 32);
        assert_eq!(u32at(b, 8) as usize, b.len());
        assert_eq!(u32at(b, 12), crc32fast::hash(&b[32..]));
        assert_eq!(u16at(b, 16), 1); // meshes
        assert_eq!(u16at(b, 18), 1); // objects
        assert_eq!(u32at(b, 20), 8); // vertices
        assert_eq!(u32at(b, 24), 4); // triangles
        assert_eq!(b.len() % 4, 0);
        // first chunk: STRS
        assert_eq!(&b[32..36], b"STRS");
    }

    #[test]
    fn string_pool_size() {
        // "a" (mesh and object share it): 2 bytes
        let j = scene(vec![cube_mesh("a", 1)], vec![obj("a", "a")]);
        let b = export_json(&j).unwrap().bytes;
        assert_eq!(u16at(&b, 28), 2);
    }

    #[test]
    fn identical_meshes_are_shared_after_colour_conversion() {
        let j = scene(
            vec![cube_mesh("one", 0xff0000), cube_mesh("two", 0xfc0000), cube_mesh("three", 0x00ff00)],
            vec![obj("o1", "one"), obj("o2", "two"), obj("o3", "three")],
        );
        let e = export_json(&j).unwrap();
        assert_eq!(e.meshes, 2, "0xff0000 and 0xfc0000 are the same RGB565");
        assert_eq!(u16at(&e.bytes, 16), 2);
        assert_eq!(u32at(&e.bytes, 20), 16);
        // objects: find OBJS and read the mesh indexes (0, 0, 1)
        let objs = find_chunk(&e.bytes, b"OBJS");
        assert_eq!(u16at(&e.bytes, objs), 0);
        assert_eq!(u16at(&e.bytes, objs + 52), 0);
        assert_eq!(u16at(&e.bytes, objs + 104), 1);
    }

    fn find_chunk(b: &[u8], id: &[u8; 4]) -> usize {
        let mut p = 32;
        while p + 8 <= b.len() {
            let n = u32at(b, p + 4) as usize;
            if &b[p..p + 4] == id {
                return p + 8;
            }
            p += 8 + ((n + 3) & !3);
        }
        panic!("no chunk");
    }

    #[test]
    fn tags_flags_and_limits() {
        let mut o1 = obj("a", "m");
        o1["tags"] = json!(["solid", "enemy"]);
        o1["twoSided"] = json!(true);
        let mut o2 = obj("b", "m");
        o2["tags"] = json!(["enemy"]);
        let j = scene(vec![cube_mesh("m", 1)], vec![o1, o2]);
        let e = export_json(&j).unwrap();
        assert_eq!(e.tags, 2);
        let objs = find_chunk(&e.bytes, b"OBJS");
        assert_eq!(u16at(&e.bytes, objs + 2), OBJ_TWO_SIDED);
        assert_eq!(u32at(&e.bytes, objs + 4), 0b11);
        assert_eq!(u16at(&e.bytes, objs + 52 + 2), 0);
        assert_eq!(u32at(&e.bytes, objs + 52 + 4), 0b10);
        // 33 distinct tags are refused with a message
        let many: Vec<serde_json::Value> = (0..33).map(|i| json!(format!("t{i}"))).collect();
        let mut o = obj("c", "m");
        o["tags"] = json!(many);
        let err = export_json(&scene(vec![cube_mesh("m", 1)], vec![o])).err().unwrap();
        assert!(err.contains("33 different tags"), "{err}");
    }

    #[test]
    fn refuses_broken_scenes() {
        let bad_idx = json!({"name": "m", "vertices": [0.0,0.0,0.0, 1.0,0.0,0.0, 0.0,1.0,0.0], "triangles": [0,1,9], "colors": [0]});
        assert!(export_json(&scene(vec![bad_idx], vec![])).is_err());
        assert!(export_json(&scene(vec![cube_mesh("m", 1)], vec![obj("a", "nope")])).is_err());
        assert!(export_json("{").is_err());
        let long = "x".repeat(64);
        assert!(export_json(&scene(vec![cube_mesh("m", 1)], vec![obj(&long, "m")])).is_err());
    }

    #[test]
    fn rgb565_values() {
        assert_eq!(rgb565(0xffffff), 0xffff);
        assert_eq!(rgb565(0xff0000), 0xf800);
        assert_eq!(rgb565(0x00ff00), 0x07e0);
        assert_eq!(rgb565(0x0000ff), 0x001f);
    }

    fn near(a: f32, b: f32) -> bool {
        (a - b).abs() < 2e-6
    }

    /// Reference values printed by jx::g3d::quat_euler (g3d_math.cpp, compiled with g++ 13).
    #[test]
    fn quat_euler_matches_the_cpp() {
        let cases: [([f32; 3], [f32; 4]); 4] = [
            ([0.7, -0.3, 0.5], [-0.0521324277, 0.363237381, 0.27944392, 0.887272179]),
            ([1.5707964, 0.2, 0.0], [0.0705928877, 0.703574181, -0.0705928877, 0.703574181]),
            ([0.0, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0]),
            ([-2.1, 0.9, -0.4], [0.367286563, -0.722502112, 0.280767202, 0.514063358]),
        ];
        for (a, q) in cases {
            let r = quat_euler(a[0], a[1], a[2]);
            assert!(near(r.x, q[0]) && near(r.y, q[1]) && near(r.z, q[2]) && near(r.w, q[3]), "{a:?}: {r:?} vs {q:?}");
        }
        // the editor stores [pitch, yaw, roll] in degrees
        let d = quat_from_degrees([-0.3f64.to_degrees(), 0.7f64.to_degrees(), 0.5f64.to_degrees()]);
        assert!(near(d.x, -0.0521324277) && near(d.y, 0.363237381) && near(d.w, 0.887272179));
    }

    #[test]
    fn memory_matches_the_device_accounting() {
        // 8 vertices, 4 triangles, 1 mesh, 1 object, no tags, pool 2:
        // o_v = 32, o_obj = 32+96 = 128, o_tri = 128+52 -> 184, o_tag = 184+32 = 216, o_str = 216, total = align8(216+3)=224
        assert_eq!(scene_memory(1, 8, 4, 1, 0, 2), 224);
    }

    /// Manual helper: J3D_IN=scene.json J3D_OUT=out.j3d cargo test export_file_from_env -- --ignored
    #[test]
    #[ignore]
    fn export_file_from_env() {
        let i = std::env::var("J3D_IN").unwrap();
        let o = std::env::var("J3D_OUT").unwrap();
        let e = export_json(&std::fs::read_to_string(i).unwrap()).unwrap();
        std::fs::write(o, &e.bytes).unwrap();
        eprintln!("meshes {} objects {} tags {} memory {} bytes {}", e.meshes, e.objects, e.tags, e.memory, e.bytes.len());
    }

    /// Loads a written scene with the real C++ loader (the simulator tool) when it has been built.
    #[test]
    fn real_loader_accepts_it() {
        let exe = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tools/sim/build_3d/Release/gfx3d_demo.exe");
        if !exe.exists() {
            eprintln!("gfx3d_demo.exe not built: skipped");
            return;
        }
        let mut o1 = obj("crate one", "box");
        o1["tags"] = json!(["solid"]);
        o1["rot"] = json!([0.0, 45.0, 0.0]);
        let mut o2 = obj("crate two", "box2");
        o2["pos"] = json!([-2.0, 0.0, -3.0]);
        let j = scene(vec![cube_mesh("box", 0xb98b52), cube_mesh("box2", 0xb98b52), cube_mesh("red", 0xff0000)], vec![o1, o2, obj("marker", "red")]);
        let e = export_json(&j).unwrap();
        let path = std::env::temp_dir().join(format!("janus-j3d-test-{}.j3d", std::process::id()));
        std::fs::write(&path, &e.bytes).unwrap();
        let out = std::process::Command::new(&exe).arg("info").arg(&path).output().unwrap();
        let text = String::from_utf8_lossy(&out.stdout).to_string();
        let _ = std::fs::remove_file(&path);
        assert!(out.status.success(), "loader refused the file: {text}");
        assert!(text.contains("2 meshes, 3 objects, 1 tags"), "{text}");
        assert!(text.contains("obj 0 'crate one' mesh 0"), "{text}");
        assert!(text.contains("obj 1 'crate two' mesh 0"), "shared mesh: {text}");
        assert!(text.contains("obj 2 'marker' mesh 1"), "{text}");
        // it also renders
        let png = std::env::temp_dir().join(format!("janus-j3d-test-{}.png", std::process::id()));
        std::fs::write(&path, &e.bytes).unwrap();
        let out = std::process::Command::new(&exe).arg("render").arg(&path).arg(&png).output().unwrap();
        assert!(out.status.success());
        assert!(std::fs::metadata(&png).map(|m| m.len() > 200).unwrap_or(false), "png written");
        let _ = std::fs::remove_file(&png);
        // corrupt one byte: the loader must refuse (CRC)
        let mut bad = e.bytes.clone();
        let n = bad.len();
        bad[n - 10] ^= 0x55;
        std::fs::write(&path, &bad).unwrap();
        let out = std::process::Command::new(&exe).arg("info").arg(&path).output().unwrap();
        let _ = std::fs::remove_file(&path);
        assert!(!out.status.success());
    }
}
