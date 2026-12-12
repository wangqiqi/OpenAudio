#!/usr/bin/env python3
"""Spike: WSOLA vs phase vocoder time-stretch, compared on objective metrics.

Usage: python3 research/spikes/time_stretch.py   (run from the repository root)
Needs numpy; reads the CC0 fixtures under samples/testdata/.
"""
import time
import numpy as np

def read_wav(path):
    import wave
    w = wave.open(path, 'rb'); sr = w.getframerate(); ch = w.getnchannels(); sw = w.getsampwidth(); n = w.getnframes()
    raw = w.readframes(n); w.close()
    assert sw == 2
    x = np.frombuffer(raw, dtype='<i2').astype(np.float64) / 32768.0
    return sr, x.reshape(-1, ch)

def hann(N): return 0.5 - 0.5*np.cos(2*np.pi*np.arange(N)/N)

# ---------------- WSOLA ----------------
def wsola(x, rate, N, Hs, tol):
    n = len(x); win = hann(N); ov = N - Hs
    xp = np.concatenate([x, np.zeros(N + tol + 1)])       # tail pad: full frames to the end
    n_out = int(round(n / rate))
    y = np.zeros(n_out + 2*N + tol + 1); grid = np.zeros_like(y)
    p_prev = 0; out = 0
    while out < n_out:
        y[out:out+N] += xp[p_prev:p_prev+N]*win; grid[out:out+N] += win
        target = p_prev + rate*Hs
        lo = max(0, int(round(target - tol))); hi = int(round(target + tol))
        natural = xp[p_prev + Hs : p_prev + Hs + ov]
        hi = min(hi, len(xp) - ov)
        def ncc(p):
            seg = xp[p : p + ov]; L = min(len(natural), len(seg))
            a = natural[:L]; b = seg[:L]
            return np.dot(a, b) / ((np.sqrt(np.dot(a, a)) + 1e-12) * (np.sqrt(np.dot(b, b)) + 1e-12))
        bp = min(max(int(round(target)), 0), len(xp) - N); best = ncc(bp)   # ties keep the natural continuation
        for p in range(lo, hi + 1):
            c = ncc(p)
            if c > best: best, bp = c, p
        p_prev = bp; out += Hs
    grid[grid < 1e-8] = 1.0
    return (y / grid)[:n_out]

# ---------------- Phase vocoder ----------------
def stft(x, N, H):
    win = hann(N); pad = N//2
    xp = np.concatenate([np.zeros(pad), x, np.zeros(pad + N)])
    F = 1 + (len(xp) - N)//H
    return np.stack([np.fft.rfft(xp[i*H:i*H+N]*win) for i in range(F)])

def istft(S, N, H, out_len):
    win = hann(N); F = S.shape[0]
    y = np.zeros((F-1)*H + N + N); norm = np.zeros_like(y)
    for i in range(F):
        f = np.fft.irfft(S[i], N); s = i*H; y[s:s+N] += f*win; norm[s:s+N] += win**2
    norm[norm < 1e-8] = 1.0
    return (y/norm)[N//2:N//2+out_len]

def pv(x, rate, N, Ha, lock=False):
    Hs = int(round(Ha*rate)); n = len(x)
    S = stft(x, N, Ha); F, K = S.shape
    n_out = int(round(n / rate))
    S_out = int(np.ceil(n_out / Hs)) + 1
    w = 2*np.pi*np.arange(K)/N
    out = np.empty((S_out, K), complex)
    ph = np.angle(S[0]).copy(); prev = np.angle(S[0]); a_prev = 0; out[0] = S[0]
    for t in range(1, S_out):
        a = min(int(round(t*rate)), F-1)
        hop_a = (a - a_prev)*Ha
        cur = np.angle(S[a]); mag = np.abs(S[a])
        if hop_a > 0:
            d = (cur - prev - w*hop_a + np.pi) % (2*np.pi) - np.pi
            ph = ph + (w + d/hop_a)*Hs
        else:
            ph = ph + w*Hs            # same analysis frame again: advance at the bin frequency
        if lock:
            # identity phase locking: bins around each peak rotate with the peak
            rot = ph - cur; ph_use = ph.copy()
            for k in range(1, K-1):
                if mag[k] > mag[k-1] and mag[k] >= mag[k+1]:
                    lo = max(0, k-2); hi = min(K, k+3); ph_use[lo:hi] = cur[lo:hi] + rot[k]
        else:
            ph_use = ph
        out[t] = mag * np.exp(1j*ph_use)
        prev = cur; a_prev = a
    return istft(out, N, Hs, n_out)

# ---------------- metrics ----------------
def xcorr_best(a, b, max_lag=4000):
    """Best normalized cross-correlation of b against a over exact integer lags."""
    n = min(len(a), len(b)); a = a[:n]; b = b[:n]
    nfft = 1 << int(np.ceil(np.log2(2*n)))
    c = np.fft.irfft(np.fft.rfft(b, nfft) * np.conj(np.fft.rfft(a, nfft)), nfft)
    ca = np.concatenate([[0.0], np.cumsum(a*a)]); cb = np.concatenate([[0.0], np.cumsum(b*b)])
    best = (0.0, 0)
    for lag in range(-max_lag, max_lag+1):
        if lag >= 0: sxy = c[lag]; ea = ca[n-lag]; eb = cb[n]-cb[lag]
        else: sxy = c[nfft+lag]; ea = ca[n]-ca[-lag]; eb = cb[n+lag]
        v = sxy/(np.sqrt(ea*eb)+1e-20)
        if abs(v) > abs(best[0]): best = (float(v), lag)
    return best

def snr_db(ref, est):
    n = min(len(ref), len(est)); e = ref[:n]-est[:n]
    return 10*np.log10(np.sum(ref[:n]**2)/(np.sum(e**2)+1e-20))

def f0_median(x, sr, N=640, H=160, fmin=80, fmax=400):
    vals = []
    for s in range(0, len(x)-N, H*4):
        f = x[s:s+N]*hann(N); e = np.sum(f*f)
        if e < 1e-6: continue
        nfft = 1 << int(np.ceil(np.log2(N + sr/fmin)))
        ac = np.fft.irfft(np.abs(np.fft.rfft(x[s:s+N], nfft))**2)[: int(sr/fmin)+1]
        pre = np.concatenate([[0], np.cumsum(f*f)])
        lo, hi = int(sr/fmax), int(sr/fmin)
        best = -2
        for lag in range(lo, hi+1):
            den = np.sqrt(max(pre[N-lag],0)*(pre[N]-pre[lag])) + 1e-12
            c = ac[lag]/den
            if c > best: best = c; bl = lag
        if best > 0.6: vals.append(sr/bl)
    return float(np.median(vals)) if vals else 0.0, len(vals)

def spectral_distance(a, b, N=2048):
    la = np.log(np.mean(np.abs(np.lib.stride_tricks.sliding_window_view(a, N)[::N//2]*hann(N)) , axis=0)+1e-9) if False else None
    Sa = np.abs(np.fft.rfft(a[: (len(a)//N)*N].reshape(-1, N), axis=1)).mean(axis=0)
    Sb = np.abs(np.fft.rfft(b[: (len(b)//N)*N].reshape(-1, N), axis=1)).mean(axis=0)
    d = 20*np.log10(Sa+1e-9) - 20*np.log10(Sb+1e-9)
    return float(np.sqrt(np.mean(d**2)))

def flatness(x, N=512, H=160):
    S = np.abs(stft(x, N, H)); S = S[:, 1:]
    g = np.exp(np.mean(np.log(S+1e-9), axis=1)); a = np.mean(S, axis=1)
    m = a > 1e-4
    return float(np.mean(g[m]/a[m])) if m.any() else 0.0

def main():
    for path in ['samples/testdata/speech/sample-speech-short.wav', 'samples/testdata/music/goldberg_aria_10s.wav']:
        sr, X = read_wav(path); x = X[:, 0]
        n = int(4.0*sr); x = x[:n]
        voiced0 = f0_median(x[: int(2*sr)], sr) if sr == 16000 else (0, 0)
        print(f'== {path} sr={sr} n={len(x)} f0={voiced0[0]:.1f}Hz({voiced0[1]}) flat={flatness(x):.3f}')
        Nw = 1 << int(np.round(np.log2(0.032*sr))); Np = 1 << int(np.round(np.log2(0.046*sr)))
        for rate in [1.0, 0.75, 1.5]:
            res = {}
            t0 = time.time(); yw = wsola(x, rate, Nw, Nw//2, Nw//2); tw = time.time()-t0
            t0 = time.time(); yp = pv(x, rate, Np, Np//4); tp = time.time()-t0
            t0 = time.time(); yl = pv(x, rate, Np, Np//4, lock=True); tl = time.time()-t0
            for name, y, tt in [('wsola', yw, tw), ('pv', yp, tp), ('pv+lock', yl, tl)]:
                back = {'wsola': lambda a, r: wsola(a, r, Nw, Nw//2, Nw//2), 'pv': lambda a, r: pv(a, r, Np, Np//4), 'pv+lock': lambda a, r: pv(a, r, Np, Np//4, True)}[name]
                yb = back(y, 1.0/rate)
                c, lag = xcorr_best(x, yb)
                f0 = f0_median(y[: int(2*sr)], sr) if sr == 16000 else (0, 0)
                print(f'  rate={rate}: {name:8s} len={len(y):7d} (want {int(round(n/rate)):7d}) t={tt*1000:6.1f}ms  roundtrip corr={c:.3f} snr={snr_db(x, yb):5.1f}dB  specdist={spectral_distance(x, y):4.1f}dB  flat={flatness(y):.3f}  f0={f0[0]:.1f}Hz({f0[1]})')


if __name__ == '__main__':
    main()
