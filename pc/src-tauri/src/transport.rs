//! Real transports: USB serial port (auto-picks the Cardputer) and TCP (the simulator).

use crate::client::Client;
use crate::proto::LinkError;
use serde::Serialize;
use std::io::{Read, Write};
use std::net::{TcpStream, ToSocketAddrs};
use std::sync::Arc;
use std::time::Duration;

pub const JANUS_VID: u16 = 0x303A;
pub const JANUS_PID: u16 = 0x1001;
pub const DEFAULT_SIM: &str = "127.0.0.1:7878";

#[derive(Debug, Clone, Serialize)]
pub struct PortInfo {
    pub name: String,
    pub description: String,
    pub vid: Option<u16>,
    pub pid: Option<u16>,
    pub janus: bool,
}

pub fn list_ports() -> Result<Vec<PortInfo>, LinkError> {
    let ports = serialport::available_ports().map_err(|e| LinkError::new("io", e.to_string()))?;
    let mut out: Vec<PortInfo> = ports
        .into_iter()
        .map(|p| match p.port_type {
            serialport::SerialPortType::UsbPort(u) => {
                let janus = u.vid == JANUS_VID && u.pid == JANUS_PID;
                let mut d = u.product.clone().unwrap_or_else(|| "USB serial".to_string());
                if janus {
                    d = "Cardputer (USB Serial/JTAG)".to_string();
                }
                PortInfo { name: p.port_name, description: d, vid: Some(u.vid), pid: Some(u.pid), janus }
            }
            serialport::SerialPortType::BluetoothPort => PortInfo {
                name: p.port_name,
                description: "Bluetooth".into(),
                vid: None,
                pid: None,
                janus: false,
            },
            _ => PortInfo { name: p.port_name, description: "Serial port".into(), vid: None, pid: None, janus: false },
        })
        .collect();
    out.sort_by(|a, b| b.janus.cmp(&a.janus).then(a.name.cmp(&b.name)));
    Ok(out)
}

/// `target`: "auto", a port name ("COM7", "/dev/ttyACM0") or "sim[:host:port]".
pub fn open(target: &str, on_close: Box<dyn FnOnce() + Send>) -> Result<Arc<Client>, LinkError> {
    if target == "sim" || target.starts_with("sim:") {
        let addr = target.strip_prefix("sim:").unwrap_or(DEFAULT_SIM);
        let addr = if addr.is_empty() { DEFAULT_SIM } else { addr };
        return open_tcp(addr, on_close);
    }
    let name = if target == "auto" || target.is_empty() {
        list_ports()?
            .into_iter()
            .find(|p| p.janus)
            .map(|p| p.name)
            .ok_or_else(|| LinkError::new("notfound", "No Cardputer found. Plug it in with the USB cable."))?
    } else {
        target.to_string()
    };
    open_serial(&name, on_close)
}

fn open_serial(name: &str, on_close: Box<dyn FnOnce() + Send>) -> Result<Arc<Client>, LinkError> {
    let port = serialport::new(name, 115_200)
        .timeout(Duration::from_millis(50))
        .open()
        .map_err(|e| LinkError::new("io", format!("Cannot open {name}: {e}")))?;
    let writer = port.try_clone().map_err(|e| LinkError::new("io", e.to_string()))?;
    Ok(Client::new(Box::new(SerialReader(port)), Box::new(writer), on_close))
}

struct SerialReader(Box<dyn serialport::SerialPort>);
impl Read for SerialReader {
    fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
        self.0.read(buf)
    }
}

fn open_tcp(addr: &str, on_close: Box<dyn FnOnce() + Send>) -> Result<Arc<Client>, LinkError> {
    let sa = addr
        .to_socket_addrs()
        .map_err(|e| LinkError::new("io", format!("Bad simulator address {addr}: {e}")))?
        .next()
        .ok_or_else(|| LinkError::new("io", format!("Bad simulator address {addr}")))?;
    let stream = TcpStream::connect_timeout(&sa, Duration::from_secs(2))
        .map_err(|e| LinkError::new("io", format!("Cannot reach the simulator at {addr}: {e}")))?;
    let _ = stream.set_nodelay(true);
    stream
        .set_read_timeout(Some(Duration::from_millis(50)))
        .map_err(|e| LinkError::new("io", e.to_string()))?;
    let writer = stream.try_clone().map_err(|e| LinkError::new("io", e.to_string()))?;
    Ok(Client::new(Box::new(TcpReader(stream)), Box::new(TcpWriter(writer)), on_close))
}

struct TcpReader(TcpStream);
impl Read for TcpReader {
    fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
        self.0.read(buf)
    }
}
struct TcpWriter(TcpStream);
impl Write for TcpWriter {
    fn write(&mut self, b: &[u8]) -> std::io::Result<usize> {
        self.0.write(b)
    }
    fn flush(&mut self) -> std::io::Result<()> {
        self.0.flush()
    }
}
impl Drop for TcpWriter {
    fn drop(&mut self) {
        let _ = self.0.shutdown(std::net::Shutdown::Both);
    }
}
