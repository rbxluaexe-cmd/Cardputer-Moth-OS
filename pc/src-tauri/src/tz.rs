//! IANA time zone name -> POSIX TZ string, from the embedded posix_tz_db table
//! (MIT licence, see data/LICENSE-posix_tz_db).

const TABLE: &str = include_str!("../data/zones.csv");

pub fn posix_for_iana(name: &str) -> Option<&'static str> {
    for line in TABLE.lines() {
        let line = line.trim();
        let Some(rest) = line.strip_prefix('"') else { continue };
        let Some((iana, tail)) = rest.split_once("\",\"") else { continue };
        if iana == name {
            return tail.strip_suffix('"');
        }
    }
    None
}

/// The PC's zone as (IANA name, POSIX TZ). Falls back to UTC.
pub fn local_zone() -> (String, String) {
    match iana_time_zone::get_timezone() {
        Ok(name) => match posix_for_iana(&name) {
            Some(p) => (name, p.to_string()),
            None => (name, "UTC0".to_string()),
        },
        Err(_) => ("UTC".to_string(), "UTC0".to_string()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn known_zones() {
        assert_eq!(posix_for_iana("Europe/Rome"), Some("CET-1CEST,M3.5.0,M10.5.0/3"));
        assert_eq!(posix_for_iana("America/New_York"), Some("EST5EDT,M3.2.0,M11.1.0"));
        assert!(posix_for_iana("Nowhere/Land").is_none());
    }

    #[test]
    fn local_zone_is_never_empty() {
        let (_, p) = local_zone();
        assert!(!p.is_empty());
    }
}
