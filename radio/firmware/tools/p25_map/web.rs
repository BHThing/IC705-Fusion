//! Single-use WebAssembly instance in a dedicated, local Web Worker.
//! The Rust mapbake encoder and the radio's mapfile reader both run here.
use aprs::map::View;
use mapbake::{bake, bake_tiled, Area, BakeError, Osm, TileOptions};
use mapfile::{open_map, Item, Map, SliceSource, TileReader};
use std::cell::RefCell;

const LIMIT: usize = 64 * 1024 * 1024;
const SEGMENTS: usize = 100000;
#[derive(Default)]
struct Job {
    input: Vec<u8>,
    data: Vec<u8>,
    header: Option<Map>,
    stats: [i32; 12],
    lines: Vec<i16>,
    labels: Vec<u8>,
}
thread_local! { static JOB:RefCell<Job>=RefCell::new(Job::default()); }

#[no_mangle]
pub extern "C" fn reserve(n: usize) -> *mut u8 {
    if n == 0 || n > LIMIT {
        return std::ptr::null_mut();
    }
    JOB.with(|slot| {
        let mut j = slot.borrow_mut();
        *j = Job::default();
        j.input.resize(n, 0);
        j.input.as_mut_ptr()
    })
}

fn build(j: &mut Job, kind: u32, lat: f64, lon: f64, radius: f64, tiled: u32) -> Result<(), u32> {
    let bytes = std::mem::take(&mut j.input);
    j.data = if kind == 2 {
        bytes
    } else {
        if !(-90.0..=90.0).contains(&lat)
            || !(-180.0..=180.0).contains(&lon)
            || !(0.1..=200.0).contains(&radius)
        {
            return Err(1);
        }
        let osm = match kind {
            1 => Osm::from_pbf(&bytes).map_err(|_| 2u32)?,
            0 => {
                let xml = std::str::from_utf8(&bytes).map_err(|_| 3u32)?;
                if !xml.contains("<osm") || !xml.contains("</osm>") {
                    return Err(3);
                }
                Osm::parse(xml)
            }
            _ => return Err(3),
        };
        drop(bytes);
        let area = Area::around(lat, lon, radius * 1000.);
        (if tiled == 1 {
            bake_tiled(&osm, area, None, &TileOptions::default())
        } else {
            bake(&osm, area, None)
        })
        .map_err(|err| match err {
            BakeError::Empty => 4u32,
            BakeError::BadArea => 1u32,
            _ => 5u32,
        })?
    };
    if j.data.len() > LIMIT {
        return Err(5);
    }
    let mut src = SliceSource(&j.data);
    let map = open_map(&mut src).map_err(|_| 6u32)?;
    let mut work = [0u8; 4096];
    let mut reader = TileReader::new(&mut work).ok_or(6u32)?;
    let verified = reader.verify(&mut src, &map).map_err(|_| 6u32)?;
    let info = map.info;
    j.stats = [
        map.version as i32,
        info.min_lat_e6,
        info.min_lon_e6,
        info.max_lat_e6,
        info.max_lon_e6,
        info.step_e6 as i32,
        map.nlevels as i32,
        verified.tiles as i32,
        0,
        0,
        0,
        0,
    ];
    j.header = Some(map);
    Ok(())
}
#[no_mangle]
pub extern "C" fn convert(kind: u32, lat: f64, lon: f64, radius: f64, tiled: u32) -> u32 {
    JOB.with(|slot| {
        build(&mut slot.borrow_mut(), kind, lat, lon, radius, tiled)
            .err()
            .unwrap_or(0)
    })
}

fn render(j: &mut Job, lat: i32, lon: i32, mpp: u32) -> Result<(), u32> {
    let header = j.header.as_ref().ok_or(6u32)?;
    let view = View::new(lat, lon, mpp, 480, 272).ok_or(1u32)?;
    let mut work = [0u8; 4096];
    let mut reader = TileReader::new(&mut work).ok_or(6u32)?;
    let mut src = SliceSource(&j.data);
    let lines = &mut j.lines;
    let labels = &mut j.labels;
    lines.clear();
    labels.clear();
    let mut total = 0;
    let stats = reader
        .draw(&mut src, header, &view, |item| match item {
            Item::Segment {
                kind,
                x0,
                y0,
                x1,
                y1,
            } => {
                total += 1;
                if lines.len() < SEGMENTS * 5 {
                    lines.extend_from_slice(&[kind.code() as i16, x0, y0, x1, y1]);
                }
            }
            Item::Label { x, y, text, .. } => {
                if labels.len() < 16384 && text.len() <= 255 {
                    labels.extend_from_slice(&x.to_le_bytes());
                    labels.extend_from_slice(&y.to_le_bytes());
                    labels.push(text.len() as u8);
                    labels.extend_from_slice(text);
                }
            }
        })
        .map_err(|_| 6u32)?;
    j.stats[8] = stats.level as i32;
    j.stats[9] = stats.tiles as i32;
    j.stats[10] = total;
    j.stats[11] = stats.reads as i32;
    Ok(())
}
#[no_mangle]
pub extern "C" fn draw(lat: i32, lon: i32, mpp: u32) -> u32 {
    JOB.with(|slot| {
        render(&mut slot.borrow_mut(), lat, lon, mpp)
            .err()
            .unwrap_or(0)
    })
}
#[no_mangle]
pub extern "C" fn ptr(which: u32) -> usize {
    JOB.with(|slot| {
        let j = slot.borrow();
        match which {
            0 => j.data.as_ptr() as usize,
            1 => j.stats.as_ptr() as usize,
            2 => j.lines.as_ptr() as usize,
            3 => j.labels.as_ptr() as usize,
            _ => 0,
        }
    })
}
#[no_mangle]
pub extern "C" fn size(which: u32) -> usize {
    JOB.with(|slot| {
        let j = slot.borrow();
        match which {
            0 => j.data.len(),
            1 => j.stats.len(),
            2 => j.lines.len(),
            3 => j.labels.len(),
            _ => 0,
        }
    })
}
