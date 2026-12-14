mod audio;
mod client;
mod commands;
mod games;
mod j3d;
mod luau;
mod media;
mod proto;
mod transport;
mod tz;

use std::collections::HashMap;
use std::sync::atomic::AtomicBool;
use std::sync::{Arc, Mutex};

#[derive(Default)]
pub struct AppState {
    pub client: Mutex<Option<Arc<client::Client>>>,
    pub cancels: Mutex<HashMap<String, Arc<AtomicBool>>>,
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .manage(AppState::default())
        .invoke_handler(tauri::generate_handler![
            commands::list_ports,
            commands::connect,
            commands::disconnect,
            commands::hello,
            commands::ls,
            commands::df,
            commands::get_file,
            commands::put_file,
            commands::get_bytes,
            commands::put_bytes,
            commands::cancel_transfer,
            commands::rm,
            commands::mv,
            commands::mkdir,
            commands::set_time,
            commands::conf_apply,
            commands::conf_theme,
            commands::play,
            commands::stop,
            commands::shot,
            commands::drive,
            commands::ring_list,
            commands::convert_audio,
            commands::local_file_info,
            commands::save_local_file,
            commands::media_probe,
            commands::media_convert,
            commands::media_save,
            commands::media_discard,
            commands::local_exists,
            commands::games_root,
            commands::games_list,
            commands::games_create,
            commands::games_rename,
            commands::games_delete,
            commands::games_files,
            commands::games_read,
            commands::games_write,
            commands::games_remove_file,
            commands::compile_luau,
            commands::j3d_export,
        ])
        .run(tauri::generate_context!())
        .expect("error while running Moth Link");
}
