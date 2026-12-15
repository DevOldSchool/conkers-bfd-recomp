# Bleep span (16 kHz samples) in each bleeped sound sample: the steady 1,421 Hz-at-22,050 tone, i.e. ~1,033 Hz at the real 16 kHz.
import numpy as np, wave, json, sys
out={}
for s in sys.argv[1:]:
    w=wave.open(f"/w/samples/wav/{s}.wav"); x=np.frombuffer(w.readframes(w.getnframes()),np.int16).astype(float)
    N=256; hop=32; fr=np.lib.stride_tricks.sliding_window_view(x,N)[::hop]*np.hanning(N); P=np.abs(np.fft.rfft(fr,axis=1))**2
    f=np.fft.rfftfreq(N,1/16000); band=(f>950)&(f<1120); r=P[:,band].sum(1)/(P.sum(1)+1e-9); rms=np.sqrt((fr**2).mean(1))
    m=(r>0.6)&(rms>300); idx=np.flatnonzero(m)
    # longest run
    best=(0,0); i=0
    while i<len(idx):
        j=i
        while j+1<len(idx) and idx[j+1]-idx[j]<=2: j+=1
        if idx[j]-idx[i]>best[1]-best[0]: best=(idx[i],idx[j])
        i=j+1
    a=best[0]*hop+N//4; b=best[1]*hop+3*N//4
    out[s]={"start":int(a),"end":int(b),"len":len(x)}
    print(s, "bleep", round(a/16000,3), round(b/16000,3), "of", round(len(x)/16000,3))
json.dump(out,open("/o/spans.json","w"),indent=1)
