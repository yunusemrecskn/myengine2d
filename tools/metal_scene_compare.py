#!/usr/bin/env python3
"""Paired Scene/ECS Metal acceptance with native thermal and raw frame proof."""
import argparse
import csv
import gzip
import itertools
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import sys
import time

sys.path.insert(0,str(Path(__file__).resolve().parent))
import render_suite as suite
import render_performance as performance
import render_checks as checks
import vulkan_compare as kernel


def matrix(profile):
    sizes=((1280,720),(1920,1080),(3840,2160)) if profile=='wide' else ((3840,2160),)
    scenarios=performance.WIDE if profile=='wide' else performance.CORE+[("ysort",50000)]
    cases=[suite.case(name,count,size) for size in sizes for name,count in scenarios]
    if profile=='sustained': cases=[c for c in cases if c['scenario']!='sparse']
    if profile in {'wide','sustained'}:
        for size in sizes:
            for level in ('Level1','Level3'):
                c=suite.case('scene',size=size,scene=f'Templates/sonfener/{level}.json')
                c['key']=level+'-'+c['key'];cases.append(c)
    return cases


def raw_summary(path,data):
    opener=gzip.open if path.suffix=='.gz' else open
    with opener(path,'rt') as file: rows=list(csv.DictReader(file))
    if not rows or len(rows)!=data['frames']: raise ValueError('raw frame count mismatch')
    ends=[];durations=[];start=data['timed_start_frame']
    for i,row in enumerate(rows,1):
        if int(row['frame_id'])!=start+i or row['scenario']!=data['scenario']: raise ValueError('raw frame identity mismatch')
        end=float(row['wall_end_ms']);duration=float(row['frame_ms'])
        if not math.isfinite(end) or not math.isfinite(duration) or duration<=0 or end<=0 or ends and end<=ends[-1]:
            raise ValueError('invalid raw frame timeline')
        ends.append(end);durations.append(duration)
    elapsed=data['elapsed_ms'];loop=data['frame_loop_ms'];drain=data['drain_ms']
    if not (0<ends[-1]<=loop<=elapsed and drain>=0 and math.isclose(loop+drain,elapsed,abs_tol=1e-6)):
        raise ValueError('raw timeline/drain mismatch')
    if not math.isclose(data['frame_avg_ms'],elapsed/len(rows),rel_tol=1e-9): raise ValueError('average excludes wall time or GPU drain')
    ordered=sorted(durations)
    for field,p in [('frame_p95_ms',.95),('frame_p99_ms',.99)]:
        index=(len(ordered)-1)*p;low=math.floor(index);high=math.ceil(index)
        expected=ordered[low]+(ordered[high]-ordered[low])*(index-low)
        if not math.isclose(data[field],expected,rel_tol=1e-9): raise ValueError('Scene percentile differs from raw interpolation')
    ends[-1]=elapsed
    windows=[]
    for q in range(4):
        begin=elapsed*q/4;end=elapsed*(q+1)/4;count=sum(begin<value<=end for value in ends)
        windows.append({'frames':count,'begin_ms':begin,'end_ms':end,'fps':count*1000/(end-begin)})
    return {'frames':len(rows),'windows':windows,'tail_fps':windows[-1]['fps'],'drain_included':True}


def image_tolerance(case,configs,left,right):
    a=configs[left]['backend'];b=configs[right]['backend']
    return 0 if a==b else suite.image_tolerance(case['scenario'],'x-'+a,'x-'+b)


def summarize(meta,rows,images,unchanged):
    names=meta['configurations'];candidate=meta['candidate'];references=[meta['baseline'],meta['vulkan']]
    legacy=meta.get('optimized_legacy')
    if legacy:references.append(legacy)
    expected={(c['key'],n,r) for c in meta['cases'] for n in names for r in range(meta['rounds'])}
    actual={(r['case'],r['configuration'],r['round']) for r in rows}
    complete=actual==expected and len(rows)==len(expected) and all(r.get('passed') is True for r in rows)
    image_expected={(c['key'],a,b,image_tolerance(c,names,a,b)) for c in meta['cases'] for a,b in itertools.combinations(names,2)}
    image_actual={(i['case'],i['left'],i['right'],i.get('tolerance')) for i in images}
    images_passed=image_actual==image_expected and len(images)==len(image_expected) and all(i['passed'] is True for i in images)
    regressions=[];groups=[];aggregate={ref:[] for ref in references}
    by_key={(r['case'],r['configuration'],r['round']):r for r in rows if r.get('passed')}
    for c in meta['cases']:
        for ref in references:
            pairs=[(by_key[c['key'],ref,r],by_key[c['key'],candidate,r]) for r in range(meta['rounds'])
                   if (c['key'],ref,r) in by_key and (c['key'],candidate,r) in by_key]
            if len(pairs)<3: continue
            entry={'case':c['key'],'reference':ref,'pairs':len(pairs)}
            gain,low,high=suite.bootstrap_ratio([a['data']['frame_avg_ms']/b['data']['frame_avg_ms'] for a,b in pairs])
            entry.update(fps_ratio=gain,ci95=[low,high]);groups.append(entry)
            for metric in ('frame_avg_ms','frame_p95_ms','frame_p99_ms'):
                result=performance.regression([(a['data'][metric],b['data'][metric]) for a,b in pairs])
                if result and result['failed']:regressions.append({'case':c['key'],'reference':ref,'metric':metric,**result})
    for ref in references:
        for r in range(meta['rounds']):
            if all((c['key'],ref,r) in by_key and (c['key'],candidate,r) in by_key for c in meta['cases']):
                gains=[by_key[c['key'],ref,r]['data']['frame_avg_ms']/by_key[c['key'],candidate,r]['data']['frame_avg_ms'] for c in meta['cases']]
                aggregate[ref].append(math.exp(statistics.mean(math.log(g) for g in gains)))
    progress={}
    for ref,ratios in aggregate.items():
        if len(ratios)>=3:
            gain,low,high=suite.bootstrap_ratio(ratios);progress[ref]={'fps_ratio':gain,'ci95':[low,high]}
    minimum=120000 if meta['protocol']=='sustained' else 10000
    duration=bool(rows) and all(r.get('data',{}).get('elapsed_ms',0)>=minimum for r in rows)
    full=meta['cases']==matrix('sustained' if meta['protocol']=='sustained' else 'wide')
    target=progress.get(meta['vulkan'],{}).get('ci95',[0])[0]
    eligible=complete and images_passed and unchanged and full and duration and meta['rounds']>=6 and meta['warmup']>=2
    accepted=eligible and not regressions and meta.get('vulkan_selection_verified') is True and target is not None and target>=1.20
    legacy_gain=progress.get(legacy,{}).get('ci95',[0])[0]
    return {'scope':'scene_renderer','accepted':accepted,'diagnostic_passed':complete and images_passed and unchanged,
            'comparison_eligible':eligible,'coverage_complete':complete,'images_passed':images_passed,'unchanged':unchanged,
            'duration_gate':duration,'full_matrix':full,'progress':progress,'groups':groups,'regressions':regressions,
            'target_lower_bound':1.20,'vulkan_reference_preselected':meta.get('vulkan_selection_verified') is True,
            'metal4_legacy_gain_confirmed':bool(eligible and not regressions and legacy and legacy_gain is not None and legacy_gain>1)}


def save(path,data):path.write_text(json.dumps(data,indent=2)+'\n')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--configurations',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--profile',choices=['core','wide','sustained'],default='wide')
    parser.add_argument('--protocol',choices=['nominal','sustained'],default='nominal')
    parser.add_argument('--rounds',type=int,default=6)
    parser.add_argument('--seconds',type=float)
    parser.add_argument('--warmup',type=float,default=2)
    parser.add_argument('--cooldown-timeout',type=float,default=300)
    parser.add_argument('--pause',type=float,default=5)
    parser.add_argument('--scenarios',nargs='+')
    args=parser.parse_args();seconds=args.seconds if args.seconds is not None else 120 if args.protocol=='sustained' else 10
    if sys.platform!='darwin':parser.error('native Apple thermal protocol requires macOS')
    if not 1<=args.rounds<=30 or not all(math.isfinite(v) for v in [seconds,args.warmup,args.cooldown_timeout,args.pause]):parser.error('invalid limits')
    if not .01<=seconds<=3600 or not 0<=args.warmup<=120 or not 0<=args.pause<=30 or not 0<=args.cooldown_timeout<=900:parser.error('invalid durations')
    definition=json.loads(args.configurations.read_text());configs=definition['configurations']
    for role in ('candidate','baseline','vulkan'):
        if definition[role] not in configs:parser.error('missing role '+role)
    if len({definition[r] for r in ('candidate','baseline','vulkan')})!=3:parser.error('comparison roles must be distinct')
    for name,cfg in configs.items():
        if cfg['backend'] not in {'metal','vulkan','opengl'} or not name or any(ch not in 'abcdefghijklmnopqrstuvwxyz0123456789-' for ch in name):parser.error('invalid configuration')
        cfg['binary']=str((suite.ROOT/cfg['binary']).resolve())
        if not Path(cfg['binary']).is_file():parser.error('missing '+cfg['binary'])
        cfg['env']=suite.parse_experiment_overrides([k+'='+v for k,v in cfg.get('env',{}).items()])
        if 'MYENGINE_GPU_TIMESTAMPS' in cfg['env']:parser.error('GPU timing policy must be common')
    if configs[definition['candidate']]['backend']!='metal' or configs[definition['baseline']]['backend']!='metal' or configs[definition['vulkan']]['backend']!='vulkan':parser.error('wrong backend roles')
    legacy=definition.get('optimized_legacy')
    if legacy:
        if legacy not in configs or legacy in {definition[r] for r in ('candidate','baseline','vulkan')}:parser.error('optimized legacy role must be distinct')
        old=configs[legacy];new=configs[definition['candidate']]
        if (old['backend']!='metal' or old['env'].get('MYENGINE_METAL_API')!='legacy' or new['env'].get('MYENGINE_METAL_API')!='metal4' or
            old['binary']!=new['binary'] or {k:v for k,v in old['env'].items() if k!='MYENGINE_METAL_API'}!={k:v for k,v in new['env'].items() if k!='MYENGINE_METAL_API'}):
            parser.error('optimized legacy must use the same binary and options as Metal4, except its API')
    out=args.out.resolve()
    if out.exists() and any(out.iterdir()):parser.error('output directory must be empty')
    out.mkdir(parents=True,exist_ok=True)
    cases=matrix(args.profile)
    if args.scenarios:cases=[c for c in cases if c['scenario'] in args.scenarios]
    if not cases:parser.error('empty matrix')
    selection=definition.get('vulkan_selection')
    selection_verified=False
    if selection:
        import vulkan_scene_select
        cfg=configs[definition['vulkan']]
        selection_verified=vulkan_scene_select.verify_selection(suite.ROOT/selection,cfg)
        if not selection_verified:parser.error('Vulkan reference selection does not match frozen binary/options/protocol')
    meta={**definition,'protocol':args.protocol,'profile':args.profile,'cases':cases,'rounds':args.rounds,'warmup':args.warmup,
          'seconds':seconds,'vulkan_selection_sha256':suite.sha256(suite.ROOT/selection) if selection else None,
          'source_sha256':kernel.source_manifest(),'binary_sha256':{c['binary']:suite.sha256(c['binary']) for c in configs.values()},
          'configuration_sha256':suite.sha256(args.configurations),'environment':suite.environment(),'vulkan_selection_verified':selection_verified,
          'policy':{'gpu_timestamps':0,'instrumentation':'throughput','depth':3,'drop_slow_frames':False,'paired_rounds':True}}
    save(out/'metadata.json',meta);rows=[];images=[];errors=[]
    base=kernel.clean_environment(0);base['MYENGINE_PIPELINE_CACHE_DIR']=str(out/'pipeline-cache')
    def run(c,name,tag,frames=120,duration=0,capture=False):
        cfg=configs[name];kernel.wait_nominal(out,tag,args.cooldown_timeout)
        raw=out/(tag+'.csv');thermal=out/(tag+'-thermal.json')
        cmd=[cfg['binary'],cfg['backend'],'--only',c['scenario'],'--count',c['count'],'--width',c['width'],'--height',c['height'],
             '--frames',frames,'--seconds',duration,'--warmup',4,'--warmup-seconds',args.warmup,'--frame-depth',3,
             '--instrumentation','throughput','--raw',raw,'--thermal-log',thermal]
        cwd=suite.ROOT
        if c.get('scene'):cmd+=['--scene',(suite.ROOT/c['scene']).resolve()];cwd=(suite.ROOT/c['scene']).parent
        if capture:cmd+=['--shots',out/(tag+'-shot')]
        result=suite.execute(cmd,cwd=cwd,env={**base,**cfg['env']},timeout=max(180,frames/50+120,duration+120))
        (out/(tag+'.log')).write_text(result.stdout+'\nSTDERR\n'+result.stderr)
        after=suite.measurement_state()
        with (out/'states.jsonl').open('a') as f:f.write(json.dumps({'run':tag,'phase':'after',**after})+'\n')
        power=suite.controlled_power_error(after) if args.protocol=='nominal' else suite.stable_power_error(after)
        values=[json.loads(line[5:]) for line in result.stdout.splitlines() if line.startswith('JSON ')]
        if power or not checks.process_passed(result) or len(values)!=1:raise RuntimeError(tag+': '+str(power or 'invalid benchmark exit/JSON'))
        data=values[0]
        if data.get('completed') is not True or data['backend']!=cfg['backend'] or data['scenario']!=c['scenario'] or data['width']!=c['width'] or data['height']!=c['height'] or data['count']!=c['count'] or data['gpu_timestamps'] or data['instrumentation']!='throughput':
            raise RuntimeError(tag+': fixture/completion/instrumentation mismatch')
        if cfg['backend']!='opengl' and data.get('frames_in_flight')!=3:raise RuntimeError(tag+': effective frame depth differs')
        if not duration and data['frames']!=frames:raise RuntimeError(tag+': trajectory length mismatch')
        trace=json.loads(thermal.read_text());error=kernel.thermal_error(trace,args.protocol,data['frames'])
        if error:raise RuntimeError(tag+': '+error)
        native=checks.metal_configuration(result.stdout+result.stderr) if cfg['backend']=='metal' else checks.vulkan_configuration(result.stdout+result.stderr) if cfg['backend']=='vulkan' else None
        api=cfg['env'].get('MYENGINE_METAL_API')
        if api in {'legacy','metal4'} and native['api']!=api:raise RuntimeError(tag+': effective Metal API differs')
        sprite=cfg['env'].get('MYENGINE_METAL_SPRITE_PATH')
        if sprite and native.get('sprite_path')!=('optimized' if sprite=='auto' else sprite):raise RuntimeError(tag+': effective sprite path differs')
        fetch=cfg['env'].get('MYENGINE_METAL_SPRITE_FETCH')
        if fetch and native.get('sprite_fetch')!=fetch:raise RuntimeError(tag+': effective sprite fetch differs')
        if cfg['backend']=='metal':
            error=checks.metal_request_error(cfg['env'],native)
            if error:raise RuntimeError(tag+': '+error)
        summary=raw_summary(raw,data)
        with raw.open('rb') as src,gzip.open(str(raw)+'.gz','wb') as dst:
            import shutil
            shutil.copyfileobj(src,dst)
        raw.unlink()
        return {'data':data,'raw_summary':summary,'effective_configuration':native,'thermal':trace,
                'evidence_sha256':{p.name:suite.sha256(p) for p in [Path(str(raw)+'.gz'),thermal,out/(tag+'.log')]}}
    try:
        compare=configs[definition['candidate']]['binary']
        for c in cases:
            key=c['key'];shots={}
            for name in configs:
                tag=key+'-'+name+'-image';run(c,name,tag,60,capture=True)
                shots[name]=out/(tag+'-shot')/(c['scenario']+'.png')
            for left,right in itertools.combinations(configs,2):
                tolerance=image_tolerance(c,configs,left,right)
                result=suite.execute([compare,'compare',shots[left],shots[right],tolerance])
                images.append({'case':key,'left':left,'right':right,'tolerance':tolerance,'passed':result.returncode==0,'detail':result.stdout+result.stderr})
                if result.returncode:raise RuntimeError(key+': image mismatch '+left+'/'+right)
            save(out/'images.json',images)
            calibration=[run(c,name,key+'-'+name+'-calibrate',120,.2)['data'] for name in configs]
            static=all(d.get('workload_static') is True for d in calibration)
            frames=max(360,math.ceil(max(1000/d['frame_avg_ms'] for d in calibration)*seconds*1.25))
            for rep in range(args.rounds):
                names=list(configs);rotate=rep%len(names);names=names[rotate:]+names[:rotate]
                if rep%2:names.reverse()
                for name in names:
                    row={'case':key,'configuration':name,'round':rep,'passed':False};rows.append(row)
                    row.update(run(c,name,f'{key}-{name}-r{rep}',frames,seconds if static else 0));row['passed']=True
                    save(out/'runs.json',rows)
                    print(key,rep,name,round(1000/row['data']['frame_avg_ms'],2),'FPS',flush=True)
                    if args.pause:time.sleep(args.pause)
    except (OSError,ValueError,KeyError,RuntimeError,subprocess.TimeoutExpired) as error:errors.append(str(error))
    except KeyboardInterrupt:errors.append('interrupted; partial evidence retained')
    finally:
        save(out/'runs.json',rows);save(out/'images.json',images)
        unchanged=(kernel.source_manifest()==meta['source_sha256'] and suite.sha256(args.configurations)==meta['configuration_sha256'] and
                   all(Path(p).is_file() and suite.sha256(p)==h for p,h in meta['binary_sha256'].items()))
        result=summarize(meta,rows,images,unchanged);result['errors']=errors
        if errors:result['accepted']=result['diagnostic_passed']=False
        save(out/'results.json',result);print(json.dumps(result['progress']),flush=True)
    return 0 if result['diagnostic_passed'] else 1


if __name__=='__main__':raise SystemExit(main())
