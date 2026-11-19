import re,sys,statistics as st
lines=open(sys.argv[1],encoding='utf-8',errors='replace').read().splitlines()
marks=[];doa=[]
for l in lines:
    m=re.match(r'#MARK n=(\d+) t=(\d+)',l)
    if m: marks.append((int(m[1]),int(m[2])))
    m=re.match(r'#DOA t=(\d+) tdoa=([+-][\d.]+) conf=([+-][\d.]+) e=([+-][\d.]+)',l)
    if m: doa.append((int(m[1]),float(m[2]),float(m[3]),float(m[4])))
labels=['L','R','F','S']
print('marks',marks)
def summ(name,seg):
    if not seg: print(f'{name}: no valid frames'); return
    td=[d[1] for d in seg]
    pos=sum(1 for x in td if x>10); neg=sum(1 for x in td if x<-10); mid=len(td)-pos-neg
    print(f'{name}: n={len(td):3d} median={st.median(td):+6.1f} mean={st.mean(td):+6.1f} sd={st.pstdev(td):5.1f} >+10:{pos} <-10:{neg} mid:{mid} med_e={st.median(d[3] for d in seg):+.1f} med_conf={st.median(d[2] for d in seg):.1f}')
for i in range(len(marks)-1):
    t0,t1=marks[i][1],marks[i+1][1]
    seg=[d for d in doa if t0<=d[0]<t1]
    summ(f'seg{i+1}[{labels[i%4] if i%5<4 else "?"}] {t0/1000:.1f}-{t1/1000:.1f}s',seg)
if marks:
    summ('before first mark',[d for d in doa if d[0]<marks[0][1]])
    summ('after last mark',[d for d in doa if d[0]>=marks[-1][1]])
