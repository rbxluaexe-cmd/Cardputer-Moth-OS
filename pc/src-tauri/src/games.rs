//! Game projects on disk: Documents/JANUS Games/<name>/ with game.json, scenes/*.json (editor JSON),
//! scripts/*.luau. The Store works on any root folder (tests use a temp dir); the Tauri commands pass Documents.
//! Every path that comes from the UI is checked: a project is a single folder name, files are relative paths without
//! `..`, drive letters or absolute roots, and delete only ever removes one project folder (one that has a game.json).

use crate::proto::LinkError;
use serde::Serialize;
use std::fs;
use std::path::{Component, Path, PathBuf};

pub const MAX_FILE_BYTES: u64 = 16 * 1024 * 1024;

type R<T> = Result<T, LinkError>;

fn bad(msg: impl Into<String>) -> LinkError {
    LinkError::new("badname", msg.into())
}

/// Project names: 1..=40 chars, no path separators or Windows-reserved characters, no leading/trailing dot or space.
pub fn check_project_name(name: &str) -> R<()> {
    let n = name.trim();
    if n.is_empty() || n.chars().count() > 40 {
        return Err(bad("A game name needs 1 to 40 characters"));
    }
    if n != name || n.ends_with('.') {
        return Err(bad("A game name cannot start or end with a space or end with a dot"));
    }
    if n.chars().any(|c| c.is_control() || "\\/:*?\"<>|".contains(c)) {
        return Err(bad("A game name cannot contain \\ / : * ? \" < > |"));
    }
    let up = n.to_ascii_uppercase();
    let stem = up.split('.').next().unwrap_or("");
    if ["CON", "PRN", "AUX", "NUL"].contains(&stem)
        || (stem.len() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem.as_bytes()[3].is_ascii_digit())
    {
        return Err(bad("That name is reserved by Windows"));
    }
    Ok(())
}

/// A relative file path inside a project (forward slashes), no `..`, at most 4 levels.
pub fn check_rel(rel: &str) -> R<PathBuf> {
    if rel.is_empty() || rel.contains('\\') || rel.contains(':') || rel.starts_with('/') {
        return Err(bad("Bad file path"));
    }
    let p = Path::new(rel);
    let mut out = PathBuf::new();
    let mut n = 0;
    for c in p.components() {
        match c {
            Component::Normal(s) => {
                let s = s.to_string_lossy();
                if s.ends_with('.') || s.ends_with(' ') {
                    return Err(bad("Bad file path"));
                }
                out.push(&*s);
                n += 1;
            }
            _ => return Err(bad("Bad file path")),
        }
    }
    if n == 0 || n > 4 {
        return Err(bad("Bad file path"));
    }
    Ok(out)
}

#[derive(Serialize, Debug, PartialEq, Eq)]
pub struct ProjectInfo {
    pub name: String,
    /// unix seconds of game.json's modification
    pub modified: u64,
}

pub struct Store {
    pub root: PathBuf,
}

impl Store {
    pub fn new(root: PathBuf) -> R<Store> {
        fs::create_dir_all(&root).map_err(|e| LinkError::new("io", format!("Cannot create {}: {e}", root.display())))?;
        Ok(Store { root })
    }

    fn dir(&self, name: &str) -> R<PathBuf> {
        check_project_name(name)?;
        Ok(self.root.join(name))
    }

    fn existing(&self, name: &str) -> R<PathBuf> {
        let d = self.dir(name)?;
        if !d.join("game.json").is_file() {
            return Err(LinkError::new("notfound", format!("No game called \"{name}\"")));
        }
        Ok(d)
    }

    pub fn list(&self) -> R<Vec<ProjectInfo>> {
        let mut out = Vec::new();
        let rd = fs::read_dir(&self.root).map_err(|e| LinkError::new("io", e.to_string()))?;
        for e in rd.flatten() {
            let gj = e.path().join("game.json");
            if let Ok(m) = fs::metadata(&gj) {
                let modified = m.modified().ok().and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok()).map_or(0, |d| d.as_secs());
                out.push(ProjectInfo { name: e.file_name().to_string_lossy().into_owned(), modified });
            }
        }
        out.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
        Ok(out)
    }

    /// Creates the folder and the given files (rel path, bytes). Fails if the project exists.
    pub fn create(&self, name: &str, files: &[(String, Vec<u8>)]) -> R<()> {
        let d = self.dir(name)?;
        if d.exists() {
            return Err(LinkError::new("exists", format!("A game called \"{name}\" already exists")));
        }
        fs::create_dir_all(&d).map_err(|e| LinkError::new("io", e.to_string()))?;
        for (rel, bytes) in files {
            self.write(name, rel, bytes)?;
        }
        Ok(())
    }

    pub fn rename(&self, old: &str, new: &str) -> R<()> {
        let from = self.existing(old)?;
        let to = self.dir(new)?;
        if to.exists() {
            return Err(LinkError::new("exists", format!("A game called \"{new}\" already exists")));
        }
        fs::rename(&from, &to).map_err(|e| LinkError::new("io", e.to_string()))
    }

    /// Removes the project folder (only a folder that holds a game.json, directly under the root).
    pub fn delete(&self, name: &str) -> R<()> {
        let d = self.existing(name)?;
        if d.parent() != Some(self.root.as_path()) {
            return Err(bad("Not a project folder"));
        }
        fs::remove_dir_all(&d).map_err(|e| LinkError::new("io", e.to_string()))
    }

    pub fn write(&self, name: &str, rel: &str, bytes: &[u8]) -> R<()> {
        if bytes.len() as u64 > MAX_FILE_BYTES {
            return Err(LinkError::new("toobig", "That file is too big for a game project"));
        }
        let d = self.dir(name)?;
        let p = d.join(check_rel(rel)?);
        if let Some(parent) = p.parent() {
            fs::create_dir_all(parent).map_err(|e| LinkError::new("io", e.to_string()))?;
        }
        // write to a temp name then rename, so a crash never leaves half a scene
        let tmp = p.with_extension("tmp-janus");
        fs::write(&tmp, bytes).map_err(|e| LinkError::new("io", e.to_string()))?;
        fs::rename(&tmp, &p).map_err(|e| LinkError::new("io", e.to_string()))
    }

    pub fn read(&self, name: &str, rel: &str) -> R<Vec<u8>> {
        let p = self.existing(name)?.join(check_rel(rel)?);
        let m = fs::metadata(&p).map_err(|_| LinkError::new("notfound", format!("No file {rel}")))?;
        if m.len() > MAX_FILE_BYTES {
            return Err(LinkError::new("toobig", "That file is too big"));
        }
        fs::read(&p).map_err(|e| LinkError::new("io", e.to_string()))
    }

    pub fn remove_file(&self, name: &str, rel: &str) -> R<()> {
        let p = self.existing(name)?.join(check_rel(rel)?);
        if !p.is_file() {
            return Err(LinkError::new("notfound", format!("No file {rel}")));
        }
        fs::remove_file(&p).map_err(|e| LinkError::new("io", e.to_string()))
    }

    /// Relative paths (forward slashes) of all files in the project, sorted.
    pub fn files(&self, name: &str) -> R<Vec<String>> {
        let d = self.existing(name)?;
        let mut out = Vec::new();
        fn walk(base: &Path, dir: &Path, out: &mut Vec<String>, depth: u32) {
            if depth > 4 {
                return;
            }
            if let Ok(rd) = fs::read_dir(dir) {
                for e in rd.flatten() {
                    let p = e.path();
                    if p.is_dir() {
                        walk(base, &p, out, depth + 1);
                    } else if let Ok(r) = p.strip_prefix(base) {
                        let s = r.to_string_lossy().replace('\\', "/");
                        if !s.ends_with(".tmp-janus") {
                            out.push(s);
                        }
                    }
                }
            }
        }
        walk(&d, &d, &mut out, 0);
        out.sort();
        Ok(out)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(tag: &str) -> PathBuf {
        let p = std::env::temp_dir().join(format!("janus-games-test-{}-{}", tag, std::process::id()));
        let _ = fs::remove_dir_all(&p);
        p
    }

    #[test]
    fn names() {
        assert!(check_project_name("Maze 2").is_ok());
        for b in ["", " x", "x ", "a/b", "a\\b", "..", "x.", "CON", "com1", "a:b", &"x".repeat(41)] {
            assert!(check_project_name(b).is_err(), "{b:?}");
        }
    }

    #[test]
    fn rel_paths() {
        assert!(check_rel("scripts/main.luau").is_ok());
        for b in ["", "../x", "a/../b", "/abs", "C:/x", "a\\b", "a/./b/../../c", "a/b/c/d/e"] {
            assert!(check_rel(b).is_err(), "{b:?}");
        }
    }

    #[test]
    fn lifecycle() {
        let root = tmp("life");
        let s = Store::new(root.clone()).unwrap();
        s.create("Maze", &[("game.json".into(), b"{}".to_vec()), ("scripts/main.luau".into(), b"print(1)".to_vec())]).unwrap();
        assert!(s.create("Maze", &[]).is_err());
        assert_eq!(s.list().unwrap().len(), 1);
        assert_eq!(s.read("Maze", "scripts/main.luau").unwrap(), b"print(1)");
        s.write("Maze", "scenes/main.json", b"{}").unwrap();
        assert_eq!(s.files("Maze").unwrap(), vec!["game.json", "scenes/main.json", "scripts/main.luau"]);
        assert!(s.read("Maze", "../../secret").is_err());
        s.rename("Maze", "Maze2").unwrap();
        assert!(s.read("Maze", "game.json").is_err());
        assert_eq!(s.list().unwrap()[0].name, "Maze2");
        s.remove_file("Maze2", "scenes/main.json").unwrap();
        s.delete("Maze2").unwrap();
        assert!(s.list().unwrap().is_empty());
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn delete_only_removes_a_project() {
        let root = tmp("del");
        let s = Store::new(root.clone()).unwrap();
        // a folder without game.json is not a project: delete must refuse and keep it
        fs::create_dir_all(root.join("Not a game")).unwrap();
        fs::write(root.join("Not a game").join("keep.txt"), b"x").unwrap();
        assert!(s.delete("Not a game").is_err());
        assert!(root.join("Not a game").join("keep.txt").exists());
        assert!(s.delete("..").is_err());
        assert!(s.delete("a/b").is_err());
        let _ = fs::remove_dir_all(root);
    }
}
