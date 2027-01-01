//! SBWX v2. Fixed header, request position and fetch time, resolved grid,
//! optional current conditions, 4 days and 12 hours, the common space
//! weather block, zero padding, then the CRC of all preceding bytes.
//! Unused fields never contain stack data. Accept v1 only via cache::load.
use super::{crc32, get_space, put_space, Pos, PosSrc, Weather, MAGIC, R, SIZE, W};
use crate::openmeteo::{Current, Day, Forecast, Hour, Hourly};
use crate::request::{WORLD_DAYS, WORLD_HOURS};

pub const VERSION: u8 = 2;
pub type Days = Forecast<{ WORLD_DAYS as usize }>;
pub type Hours = Hourly<{ WORLD_HOURS as usize }>;

fn valid_point(lat: i32, lon: i32) -> bool {
    (-90_000_000..=90_000_000).contains(&lat) && (-180_000_000..=180_000_000).contains(&lon)
}

fn valid(temp: Option<i16>, pop: Option<u8>, dir: Option<u16>, code: Option<u16>) -> bool {
    temp.is_none_or(|t| (-1500..=1500).contains(&t))
        && pop.is_none_or(|n| n <= 100)
        && dir.is_none_or(|n| n <= 360)
        && code.is_none_or(|n| n <= 99)
}

/// Write the forecast from the same successful HTTP response as the hourly
/// series. On failure leave the caller responsible for not writing the buffer.
pub fn save(wx: &Weather, fc: &Days, hr: &Hours, at: u32, out: &mut [u8]) -> Option<usize> {
    let pos = wx.pos?;
    if at == 0
        || !valid_point(pos.lat_e6, pos.lon_e6)
        || !valid_point(fc.lat_e6, fc.lon_e6)
        || fc.daily.n > WORLD_DAYS
        || hr.n > WORLD_HOURS
        || (fc.current.is_none() && fc.daily.n == 0)
    {
        return None;
    }
    let b = out.get_mut(..SIZE)?;
    b.fill(0);
    let mut w = W { b, i: 0, ok: true };
    w.put(MAGIC);
    w.u8(VERSION);
    w.u8(0);
    w.u16(SIZE as u16);
    w.u8(pos.src as u8);
    w.i32(pos.lat_e6);
    w.i32(pos.lon_e6);
    w.u32(at);
    w.i32(fc.lat_e6);
    w.i32(fc.lon_e6);
    w.i32(fc.elevation_m.unwrap_or(i32::MIN));
    w.u8(u8::from(fc.current.is_some()));
    let c = fc.current.unwrap_or_default();
    w.u32(c.time);
    w.ou16(c.code);
    w.oi16(c.temp_c10);
    w.oi16(c.feels_c10);
    w.ou8(c.rh);
    w.ou16(c.wind_kmh10);
    w.ou16(c.gust_kmh10);
    w.ou16(c.wind_dir);
    w.ou16(c.press_hpa10);
    w.u8(fc.daily.n);
    for day in &fc.daily.days {
        w.u32(day.date);
        w.ou16(day.code);
        w.oi16(day.hi_c10);
        w.oi16(day.lo_c10);
        w.ou8(day.pop);
        w.ou16(day.wind_hi_kmh10);
        w.ou16(day.wind_dir);
    }
    w.u8(hr.n);
    for h in &hr.hours {
        w.u32(h.time);
        w.ou16(h.code);
        w.oi16(h.temp_c10);
        w.ou8(h.pop);
        w.ou16(h.wind_kmh10);
        w.ou16(h.wind_dir);
    }
    put_space(&mut w, wx);
    if !w.ok || w.i > SIZE - 4 {
        return None;
    }
    let crc = crc32(w.b.get(..SIZE - 4)?);
    w.i = SIZE - 4;
    w.u32(crc);
    w.ok.then_some(SIZE)
}

/// Check all bounds, presence flags and CRC before replacing the caller's
/// last good forecast. This also rejects a valid-CRC impossible count.
pub fn load(b: &[u8]) -> Option<(Weather, Days, Hours, u32)> {
    if b.len() != SIZE {
        return None;
    }
    let (body, crc) = b.split_at(SIZE - 4);
    if crc32(body).to_le_bytes() != *crc {
        return None;
    }
    let mut r = R { b: body, i: 0 };
    if r.take(4)? != MAGIC || r.u8()? != VERSION || r.u8()? != 0 || usize::from(r.u16()?) != SIZE {
        return None;
    }
    let mut wx = Weather::new();
    let src = match r.u8()? {
        1 => PosSrc::Gps,
        2 => PosSrc::Grid,
        _ => return None,
    };
    let (lat_e6, lon_e6, at) = (r.i32()?, r.i32()?, r.u32()?);
    wx.pos = Some(Pos {
        src,
        lat_e6,
        lon_e6,
    });
    let mut fc = Days::new();
    fc.lat_e6 = r.i32()?;
    fc.lon_e6 = r.i32()?;
    let elev = r.i32()?;
    fc.elevation_m = (elev != i32::MIN).then_some(elev);
    if at == 0 || !valid_point(lat_e6, lon_e6) || !valid_point(fc.lat_e6, fc.lon_e6) {
        return None;
    }
    let have = r.bool()?;
    let c = Current {
        time: r.u32()?,
        code: r.ou16()?,
        temp_c10: r.oi16()?,
        feels_c10: r.oi16()?,
        rh: r.ou8()?,
        wind_kmh10: r.ou16()?,
        gust_kmh10: r.ou16()?,
        wind_dir: r.ou16()?,
        press_hpa10: r.ou16()?,
    };
    if !valid(c.temp_c10, c.rh, c.wind_dir, c.code)
        || !valid(c.feels_c10, None, None, None)
        || c.press_hpa10.is_some_and(|p| p > 13000)
    {
        return None;
    }
    fc.current = have.then_some(c);
    fc.daily.n = r.u8()?;
    if fc.daily.n > WORLD_DAYS || (!have && fc.daily.n == 0) {
        return None;
    }
    for d in &mut fc.daily.days {
        *d = Day {
            date: r.u32()?,
            code: r.ou16()?,
            hi_c10: r.oi16()?,
            lo_c10: r.oi16()?,
            pop: r.ou8()?,
            wind_hi_kmh10: r.ou16()?,
            wind_dir: r.ou16()?,
        };
        if !valid(d.hi_c10, d.pop, d.wind_dir, d.code) || !valid(d.lo_c10, None, None, None) {
            return None;
        }
    }
    let mut hr = Hours::new();
    hr.n = r.u8()?;
    if hr.n > WORLD_HOURS {
        return None;
    }
    for h in &mut hr.hours {
        *h = Hour {
            time: r.u32()?,
            code: r.ou16()?,
            temp_c10: r.oi16()?,
            pop: r.ou8()?,
            wind_kmh10: r.ou16()?,
            wind_dir: r.ou16()?,
        };
        if !valid(h.temp_c10, h.pop, h.wind_dir, h.code) {
            return None;
        }
    }
    get_space(&mut r, &mut wx)?;
    if r.b.get(r.i..)?.iter().any(|b| *b != 0) {
        return None;
    }
    Some((wx, fc, hr, at))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::swpc::At;

    fn sample() -> (Weather, Days, Hours, u32) {
        let t = 1_798_426_800;
        let mut wx = Weather::new();
        wx.space.solar.sfi_x10 = Some(At { v: 1032, t });
        wx.space_at = t;
        wx.pos = Some(Pos {
            src: PosSrc::Grid,
            lat_e6: 40_000_000,
            lon_e6: 116_000_000,
        });
        let mut fc = Days::new();
        fc.lat_e6 = 40_005_000;
        fc.lon_e6 = 116_000_000;
        fc.elevation_m = Some(73);
        fc.current = Some(Current {
            temp_c10: Some(-46),
            code: Some(0),
            time: t,
            rh: Some(25),
            wind_dir: Some(270),
            press_hpa10: Some(10370),
            ..Current::default()
        });
        fc.daily.n = WORLD_DAYS;
        for (i, d) in fc.daily.days.iter_mut().enumerate() {
            d.date = t - 10800 + 86400 * i as u32;
            d.hi_c10 = Some(-2);
            d.lo_c10 = Some(-107);
        }
        let mut hr = Hours::new();
        hr.n = WORLD_HOURS;
        for (i, h) in hr.hours.iter_mut().enumerate() {
            h.time = t + 3600 * i as u32;
            h.temp_c10 = Some(-46 - (i as i16) * 3);
            h.pop = Some(2 * i as u8);
        }
        (wx, fc, hr, t)
    }

    #[test]
    fn keeps_current_days_hours_and_swpc() {
        let (wx, fc, hr, at) = sample();
        let mut a = [0xffu8; SIZE];
        assert_eq!(save(&wx, &fc, &hr, at, &mut a), Some(SIZE));
        assert_eq!(load(&a), Some((wx, fc, hr, at)));
        assert!(super::super::load(&a).is_none());
        let mut b = [0u8; SIZE];
        assert_eq!(save(&wx, &fc, &hr, at, &mut b), Some(SIZE));
        assert_eq!(a, b);
        assert!(super::super::save(&wx, &mut b).is_some());
        assert!(load(&b).is_none());
        assert_eq!(super::super::load(&b), Some(wx));
    }

    #[test]
    fn torn_record_and_malformed_fields_are_rejected() {
        let (wx, fc, hr, at) = sample();
        let mut a = [0u8; SIZE];
        assert!(save(&wx, &fc, &hr, at, &mut a[..SIZE - 1]).is_none());
        assert_eq!(save(&wx, &fc, &hr, at, &mut a), Some(SIZE));
        for n in 0..SIZE {
            assert!(load(&a[..n]).is_none());
        }
        for i in [0, 4, 8, 33, 44, 53, 114, SIZE - 5, SIZE - 4, SIZE - 1] {
            let mut b = a;
            b[i] ^= 0x80;
            assert!(load(&b).is_none());
        }
        for (at, v) in [
            (0, 0),
            (4, 1),
            (8, 3),
            (33, 2),
            (44, 101),
            (53, 5),
            (114, 13),
            (SIZE - 5, 1),
        ] {
            let mut b = a;
            b[at] = v;
            let crc = crc32(&b[..SIZE - 4]);
            b[SIZE - 4..].copy_from_slice(&crc.to_le_bytes());
            assert!(load(&b).is_none(), "accepted invalid field at {at}");
        }
    }
}
