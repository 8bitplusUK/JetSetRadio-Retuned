# input_age.py LOG [from_vblank to_vblank]: how old the pad data in each picture is (DREAM_INPUT_LOG, dreamcomp input_trace.h)
import sys, collections
f=sys.argv[1]; a=int(sys.argv[2]) if len(sys.argv)>2 else 7500; b=int(sys.argv[3]) if len(sys.argv)>3 else 9290
H={};used={};S={};D={};R={};done=sending=None; case=collections.Counter(); vb=collections.Counter(); got=None; state=(None,None)
out={k:[] for k in ('read to step','step to draw end','draw end to render','read to in-between','read to real','read to first')}
seen=set(); first=set(); renders=collections.Counter(); order=collections.Counter(); hv={}; sv={}; mc=0
for l in open(f):
    w,v,c,t,i=l.split(); v=int(v);c=int(c);t=int(t)/1e6;i=int(i); inr=a<=v<b
    if w=='H': H[i]=t; hv[i]=v
    elif w=='M': sending=i; mc=c
    elif w=='C': done=i; sending=None
    elif w=='G': got=i; state=(sending,done)
    elif w=='S':
        S[i]=t; used[i]=got; sv[i]=v
        if inr and got in H:
            case['newer transfer still running' if state[0] else 'transfer already done']+=1
            order[max(H)-got]+=1; vb[v-hv[got]]+=1; out['read to step'].append(t-H[got])
    elif w=='D':
        D[i]=t
        if inr: out['step to draw end'].append(t-S[i])
    elif w=='R':
        R[i]=t; renders[i]+=1
        if inr and i in D: out['draw end to render'].append(t-D[i])
    elif w in 'BP' and inr and used.get(i) in H and (w,i) not in seen:
        seen.add((w,i)); age=t-H[used[i]]
        out['read to in-between' if w=='B' else 'read to real'].append(age)
        if i not in first: first.add(i); out['read to first'].append(age)
def q(x):
    x=sorted(x); n=len(x); k=int(n*.95); return f'n {n:5d}  mean {sum(x)/n:6.1f}  median {x[n//2]:6.1f}  slowest 5 %: from {x[k]:6.1f}, mean {sum(x[k:])/len(x[k:]):6.1f}  max {x[-1]:6.1f} ms'
for k,x in out.items():
    if x: print(f'{k:20s}',q(x))
print('when the game copied its pads:',dict(case)); print('newer host reads at the step:',dict(order)); print('vblanks from read to step:',dict(vb))
print('renders per step:',dict(collections.Counter(renders[s] for s in S if a<=sv[s]<b)))
