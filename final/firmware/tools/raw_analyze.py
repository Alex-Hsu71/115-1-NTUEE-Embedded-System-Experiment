import sys, cmath, math, re
txt=open(sys.argv[1],encoding='utf-8',errors='replace').read()
body=txt.split('#RAWBEGIN')[1].split('#RAWEND')[0]
pairs=re.findall(r'(-?\d+),(-?\d+)',body)
L=[int(a) for a,b in pairs]; R=[int(b) for a,b in pairs]
N=len(L); fs=48077.0
print('N',N,'meanL',sum(L)/N,'meanR',sum(R)/N)
mL=sum(L)/N; mR=sum(R)/N; L=[x-mL for x in L]; R=[x-mR for x in R]
def fft(x):
    n=len(x)
    if n==1: return x
    e=fft(x[0::2]); o=fft(x[1::2])
    t=[cmath.exp(-2j*math.pi*k/n)*o[k] for k in range(n//2)]
    return [e[k]+t[k] for k in range(n//2)]+[e[k]-t[k] for k in range(n//2)]
M=1024; hann=[0.5-0.5*math.cos(2*math.pi*i/(M-1)) for i in range(M)]
Sll=[0.0]*(M//2); Srr=[0.0]*(M//2); Slr=[0j]*(M//2); segs=0
for s in range(0,N-M,M//2):
    X=fft([complex(L[s+i]*hann[i]) for i in range(M)]); Y=fft([complex(R[s+i]*hann[i]) for i in range(M)])
    for k in range(M//2):
        Sll[k]+=abs(X[k])**2; Srr[k]+=abs(Y[k])**2; Slr[k]+=X[k].conjugate()*Y[k]
    segs+=1
bands=[(50,200),(200,500),(500,1000),(1000,2000),(2000,3000),(3000,4000),(4000,6000),(6000,8000),(8000,12000),(12000,20000)]
print(f'{"band Hz":>12} {"PL dB":>7} {"PR dB":>7} {"coh":>5} {"phase-slope delay us":>21}')
for lo,hi in bands:
    ks=[k for k in range(1,M//2) if lo<=k*fs/M<hi]
    pl=10*math.log10(sum(Sll[k] for k in ks)/len(ks)+1e-9); pr=10*math.log10(sum(Srr[k] for k in ks)/len(ks)+1e-9)
    coh=sum(abs(Slr[k])**2/(Sll[k]*Srr[k]+1e-30) for k in ks)/len(ks)
    # weighted LS delay: phase(Slr)= -w*tau  => tau = -sum(w*ph*W)/sum(w^2*W)
    num=den=0
    for k in ks:
        w=2*math.pi*k*fs/M; ph=cmath.phase(Slr[k]); W=abs(Slr[k])
        num+=w*ph*W; den+=w*w*W
    tau=-num/den*1e6 if den else 0
    print(f'{lo:>5}-{hi:<6} {pl:7.1f} {pr:7.1f} {coh:5.2f} {tau:21.1f}')
