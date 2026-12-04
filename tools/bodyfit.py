# Fits the violin body response used by SJAM Strings (Source/DSP/BodyData.h) from the VSCO 2 CE
# solo violin vibrato recordings (CC0): https://github.com/sgossner/VSCO-2-CE "Strings/Solo Violin/Arco Vib".
# Usage: python3 bodyfit.py <smoothness>   (v1.1 used 96 points/octave, smoothness 0.03, detail x1.6 then x2.5)
import numpy as np, wave, glob, re, sys
def load(p):
    w=wave.open(p); n=w.getnframes(); ch=w.getnchannels(); sw=w.getsampwidth(); sr=w.getframerate(); b=w.readframes(n)
    if sw==3:
        a=np.frombuffer(b,dtype=np.uint8).reshape(-1,3).astype(np.int32); v=(a[:,0]|(a[:,1]<<8)|(a[:,2]<<16)); v=np.where(v>=2**23,v-2**24,v)/2**23
    else: v=np.frombuffer(b,dtype=np.int16)/32768
    return v.reshape(-1,ch).mean(1), sr
pcs={'C':0,'D':2,'E':4,'F':5,'G':7,'A':9,'B':11}
files=sorted(glob.glob("/home/claude/vscodl/vsco/Strings/Solo Violin/Arco Vib/*.wav"))
FMIN,FMAX,BPO=180.0,11000.0,96
nb=int(np.log2(FMAX/FMIN)*BPO)+1; centers=FMIN*2**(np.arange(nb)/BPO)
rows=[]  # (file_idx, harm_global_idx, bin, logamp, weight)
hidx={}
for fi,p in enumerate(files):
    m=re.search(r'_([A-G])(#?)(\d)_([pf])',p); note=(int(m[3])+1)*12+pcs[m[1]]+(1 if m[2] else 0); f0=440*2**((note-69)/12)
    x,sr=load(p); env=np.convolve(np.abs(x),np.ones(480)/480,'same'); on=np.argmax(env>env.max()*0.05)
    end=len(x)-np.argmax(env[::-1]>env.max()*0.1)
    a,b=on+int(0.5*sr), end-int(0.3*sr)
    if b-a<sr: continue
    t=np.arange(b-a)/sr; seg=x[a:b]
    # track fundamental frequency precisely (cents) via heterodyne of h=2 or 1
    def het(fc,bw):
        z=seg*np.exp(-2j*np.pi*fc*t); k=int(sr/bw); ker=np.hanning(k); ker/=ker.sum(); z=np.convolve(z,ker,'same'); return z
    z=het(f0,min(60,f0*0.4)); ph=np.unwrap(np.angle(z)); finst=f0+np.gradient(ph)*sr/(2*np.pi)
    ks=int(sr*0.03); finst=np.convolve(finst,np.ones(ks)/ks,'same')
    phase=2*np.pi*np.cumsum(finst)/sr   # running phase of the fundamental
    dec=int(sr/100)
    H=int(min(40,FMAX/(f0*1.03)))
    for h in range(1,H+1):
        # demodulate harmonic h by following the tracked phase
        zz=seg*np.exp(-1j*h*phase); k=int(sr/min(60,f0*0.45)); ker=np.hanning(k); ker/=ker.sum(); zz=np.convolve(zz,ker,'same')
        A=np.abs(zz)[::dec]; F=(finst*h)[::dec]
        good=A>np.max(A)*1e-3
        key=(fi,h); hidx[key]=len(hidx)
        for Ai,Fi in zip(A[good][5:-5],F[good][5:-5]):
            bi=np.log2(Fi/FMIN)*BPO
            if bi<0 or bi>nb-1: continue
            rows.append((hidx[key],bi,np.log(Ai+1e-12)))
rows=np.array(rows); print("points",len(rows),"harmonic-tracks",len(hidx),"bins",nb, file=sys.stderr)
# model: logA = s[track] + interp(Hb, bin) ; solve sparse LS with smoothness
import scipy.sparse as sp, scipy.sparse.linalg as spl
n=len(rows); T=len(hidx)
tr=rows[:,0].astype(int); bi=rows[:,1]; b0=np.floor(bi).astype(int); fr=bi-b0; b1=np.minimum(b0+1,nb-1)
I=np.r_[np.arange(n),np.arange(n),np.arange(n)]; J=np.r_[tr, T+b0, T+b1]; V=np.r_[np.ones(n),1-fr,fr]
A=sp.csr_matrix((V,(I,J)),shape=(n,T+nb)); y=rows[:,2]
# smoothness (2nd difference) on H, weight lam
lam=float(sys.argv[1]) if len(sys.argv)>1 else 3.0
D=sp.diags([1,-2,1],[0,1,2],shape=(nb-2,nb)); Dz=sp.hstack([sp.csr_matrix((nb-2,T)),D])
# anchor mean of H to 0
Z=sp.hstack([sp.csr_matrix((1,T)),sp.csr_matrix(np.ones((1,nb))/nb)])
M=sp.vstack([A, lam*np.sqrt(n/nb)*Dz, 100*Z]).tocsr(); yy=np.r_[y,np.zeros(nb-2),0]
sol=spl.lsqr(M,yy,atol=1e-10,btol=1e-10,iter_lim=20000)[0]
Hdb=20/np.log(10)*sol[T:]
cover=np.bincount(np.clip(np.round(bi).astype(int),0,nb-1),minlength=nb)
np.save("body_db.npy",np.c_[centers,Hdb,cover])
for c,h,cv in zip(centers[::6],Hdb[::6],cover[::6]): print("%7.0f Hz %6.1f dB  (%d pts)"%(c,h,cv))
