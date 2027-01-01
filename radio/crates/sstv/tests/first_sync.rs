//! First-sync acquisition through the real PCM input, including a stalled sender.
use sstv::{Decoder, Encoder, Event, Image, Mode, RX_RATE};

struct Grey;
impl Image for Grey {
    fn line(&mut self, _: usize, row: &mut [u8]) {
        row.fill(146);
    }
}

// 300 ms leader / 10 ms break / 300 ms leader / ten 30 ms VIS slots.
const SYNC: usize = 910 * 12;

fn beginning() -> Vec<i16> {
    let mut tx = Encoder::new();
    assert!(tx.start(Mode::PD240, RX_RATE));
    let mut image = Grey;
    (0..SYNC + 6 * 12000 + 1000)
        .map(|_| tx.next_sample(&mut image).unwrap())
        .collect()
}

fn first_lines(audio: &[i16], chunk: usize) -> Vec<u8> {
    let mut d = Decoder::new();
    let mut start = false;
    let mut rows = 0;
    let mut pixels = Vec::new();
    for x in audio.chunks(chunk) {
        d.push(x, |e| match e {
            Event::Start(m) => {
                assert!(!start);
                assert_eq!(m, Mode::PD240);
                start = true;
            }
            Event::Line { y, rgb } => {
                assert!(start);
                assert_eq!(y, rows);
                rows += 1;
                pixels.extend_from_slice(rgb);
            }
            _ => panic!("a valid PD240 prefix cannot end the frame"),
        });
    }
    assert_eq!(rows, 12);
    pixels
}

#[test]
fn short_bursts_do_not_split_the_first_sync() {
    // At 12 kHz PD240's first 20 ms sync is 240 samples. An early
    // false edge here would put the next sync outside the line tracker.
    let clean = beginning();
    let want = first_lines(&clean, 120);
    for (count, chunk) in [(2, 1), (3, 37), (5, 120), (8, 997)] {
        let mut a = clean.clone();
        for v in &mut a[SYNC + 79..SYNC + 79 + count] {
            *v = -*v;
        }
        assert_eq!(first_lines(&a, chunk), want);
        a[SYNC + 79..SYNC + 79 + count].fill(0);
        assert_eq!(first_lines(&a, chunk), want);
    }
}

#[test]
fn a_stuck_sync_loses_once_then_the_next_transmission_can_start() {
    let mut d = Decoder::new();
    let next = beginning();
    let mut audio = next[..SYNC + 50].to_vec();
    // Extend the continuous 1200 Hz tone by 100 ms using its exact period.
    for _ in 0..120 {
        audio.extend_from_within(SYNC + 40..SYNC + 50);
    }
    let mut starts = 0;
    let mut lost = 0;
    d.push(&audio, |e| match e {
        Event::Start(Mode::PD240) => starts += 1,
        Event::Lost => lost += 1,
        _ => panic!("no picture data was sent"),
    });
    assert_eq!((starts, lost), (1, 1));
    assert!(!d.busy());
    let mut rows = 0;
    d.push(&next, |e| match e {
        Event::Start(Mode::PD240) => starts += 1,
        Event::Line { .. } => rows += 1,
        _ => panic!("the next picture should start normally"),
    });
    assert_eq!((starts, rows), (2, 12));
}

#[test]
fn noisy_start_bits_keep_their_timing() {
    // Triangular noise from 12-bit uniforms, shaped with the four taps
    // [1, 1, -1, -1] to suppress DC and Nyquist, scaled to ~1433 counts
    // RMS against the ~5657 count carrier (12 dB full-band audio SNR).
    // Only check start/line timing. No assertion about image fidelity.
    let clean = beginning();
    for seed in [705u32, 7050180, 0x20260421, 0x598573] {
        let mut state = seed;
        let mut rand = || {
            state = state.wrapping_mul(1664525).wrapping_add(1013904223);
            (state >> 20) as i32
        };
        let mut audio = clean.clone();
        let (mut a, mut b, mut c) = (0, 0, 0);
        for x in &mut audio {
            let v = rand() + rand() - 4095;
            *x += ((v + a - b - c) * 3 / 7) as i16;
            (a, b, c) = (v, a, b);
        }
        let power = |samples: &[i16]| samples.iter().map(|&v| f64::from(v).powi(2)).sum::<f64>();
        let noise = audio
            .iter()
            .zip(&clean)
            .map(|(&x, &s)| x - s)
            .collect::<Vec<_>>();
        let snr = 10.0 * (power(&clean) / power(&noise)).log10();
        assert!((11.7..12.2).contains(&snr));
        let _ = first_lines(&audio, 97);
    }
}
