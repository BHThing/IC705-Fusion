//! Same VIS 0 and line length. Only the position of the 3 ms field differs.
use sstv::{Encoder, Event, Image, Mode, SmallDecoder};

struct Bands(u8);
impl Image for Bands {
    fn line(&mut self, y: usize, row: &mut [u8]) {
        for (x, pixel) in row.chunks_exact_mut(3).enumerate() {
            let level = match x {
                0..=23 => self.0,
                24..=55 => 203,
                56..=88 => 33,
                89..=121 => 188,
                // On black and white, the studio-range luminance tone
                // approaches a valid separator. Exercise both polarities.
                _ if y % 2 == 0 => 0,
                _ => 255,
            };
            pixel.fill(level);
        }
    }
}

fn audio(tx: &mut Encoder, porch: bool, shade: u8) -> Vec<i16> {
    let ok = if porch {
        tx.start_r12_porch(12000)
    } else {
        tx.start(Mode::R12, 12000)
    };
    assert!(ok);
    let mut image = Bands(shade);
    let mut out = Vec::new();
    while let Some(sample) = tx.next_sample(&mut image) {
        out.push(sample);
    }
    assert_eq!(out.len(), 154_920);
    out
}

fn receive(rx: &mut SmallDecoder, pcm: &[i16]) {
    let (mut starts, mut ends, mut rows) = (0, 0, 0);
    // Let the demodulator flush its group delay, like a live audio stream.
    for chunk in pcm.chunks(179).chain([&[0i16; 120][..]]) {
        rx.push(chunk, |evt| match evt {
            Event::Start(mode) => {
                assert_eq!(mode, Mode::R12);
                starts += 1;
            }
            Event::Line { y, rgb } => {
                assert_eq!(y, rows);
                assert_eq!(rgb.len(), 3 * 160);
                // The displacement would be eight columns without detection.
                for (x, value) in [(27, 203), (52, 203), (59, 33), (85, 33), (92, 188)] {
                    for &c in &rgb[3 * x..3 * x + 3] {
                        assert!(c.abs_diff(value) <= 13, "line {y}, x {x}: {c} vs {value}");
                    }
                }
                rows += 1;
            }
            Event::End => ends += 1,
            Event::Lost => panic!("lost Robot 12"),
        });
    }
    assert_eq!((starts, ends, rows), (1, 1, 120));
}

#[test]
fn detect_both_timings_and_reset_on_the_next_picture() {
    let mut tx = Encoder::new();
    assert!(!tx.start_r12_porch(7999));
    assert!(!tx.start_r12_porch(48001));
    let mut rx = SmallDecoder::new();
    for shade in [0, 68, 255] {
        let default = audio(&mut tx, false, shade);
        let alternate = audio(&mut tx, true, shade);
        assert_eq!(&default[..10920], &alternate[..10920]);
        assert_ne!(&default[10920..], &alternate[10920..]);
        assert_eq!(default, audio(&mut tx, false, shade));
        for pcm in [&default, &alternate, &default] {
            receive(&mut rx, pcm);
        }
    }
}
