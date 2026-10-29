#!/usr/bin/env python3
"""Paired M4 kernel comparison with native thermal history and raw frame evidence.

Nominal rejects nonzero thermal states. Sustained starts each run nominal,
then retains fair/serious states and all slow frames. Neither protocol accepts
the full renderer: ECS, UI, text, lights and postprocess need separate gates.
"""
import argparse
import csv
import itertools
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import time

import render_suite as suite


CONFIGURATIONS={
    'vulkan-driver':('vulkan',{'MYENGINE_VK_DESCRIPTOR_MODE':'driver','MYENGINE_VK_SPRITE_COLOR':'interpolated','MYENGINE_VK_SOLID_SPRITES':'0'}),
    'vulkan-classic':('vulkan',{'MYENGINE_VK_DESCRIPTOR_MODE':'classic','MYENGINE_VK_SPRITE_COLOR':'interpolated','MYENGINE_VK_SOLID_SPRITES':'0'}),
    'vulkan-packed':('vulkan',{'MYENGINE_VK_DESCRIPTOR_MODE':'classic','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'0'}),
    'vulkan-solid':('vulkan',{'MYENGINE_VK_DESCRIPTOR_MODE':'classic','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'1'}),
    'vulkan-solid-async':('vulkan',{'MYENGINE_VK_DESCRIPTOR_MODE':'classic','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'1','MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS':'0'}),
    'vulkan-solid-wide':('vulkan',{'MYENGINE_VK_DESCRIPTOR_MODE':'classic','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'1','MYENGINE_VK_RETAINED_PACKET_CAP':'100000'}),
    'metal':('metal',{}),
    'metal-legacy':('metal',{'MYENGINE_METAL_API':'legacy'}),
    'metal4':('metal',{'MYENGINE_METAL_API':'metal4'}),
    'metal4-fast':('metal',{'MYENGINE_METAL_API':'metal4','MYENGINE_METAL_SPRITE_PATH':'auto'}),
    'metal-legacy-fast':('metal',{'MYENGINE_METAL_API':'legacy','MYENGINE_METAL_SPRITE_PATH':'auto'}),
    'metal4-all-stages':('metal',{'MYENGINE_METAL_API':'metal4','MYENGINE_METAL_BARRIER':'all'}),
    'metal4-eager-events':('metal',{'MYENGINE_METAL_API':'metal4','MYENGINE_METAL_EAGER_EVENTS':'1'}),
    'opengl':('opengl',{}),
}


def thermal_error(trace,protocol,frames):
    if trace.get('source')!='NSProcessInfo.thermalState' or trace.get('completed') is not True:
        return 'missing or incomplete native thermal history'
    points=trace.get('samples',[])
    if not points: return 'empty native thermal history'
    previous=-1;previous_frame=-1
    measurement=[]
    for point in points:
        elapsed=point.get('elapsed_ms')
        if type(elapsed) not in (int,float) or not math.isfinite(elapsed) or elapsed<previous:
            return 'non-monotonic thermal history'
        if previous>=0 and elapsed-previous>1500: return 'native thermal sampling gap exceeds 1.5s'
        previous=elapsed
        frame=point.get('submitted_frame')
        if type(frame) is not int or frame<previous_frame or point.get('phase') not in {'warmup','measurement'}:
            return 'invalid native frame/phase history'
        previous_frame=frame
        state=point.get('state')
        if type(state) is not int or state not in range(4): return 'unknown thermal state'
        if state==3: return 'critical thermal state: partial result retained'
        if protocol=='nominal' and state!=0: return 'nominal protocol requires state 0 throughout'
        if point.get('phase')=='measurement': measurement.append(point)
    if len(measurement)<2 or measurement[-1]['submitted_frame']-measurement[0]['submitted_frame']!=frames:
        return 'thermal history does not cover all timed frames'
    return None


def read_raw(path,data):
    with path.open() as file: rows=list(csv.DictReader(file))
    if len(rows)!=data['frames'] or not rows: raise ValueError('raw frame coverage mismatch')
    ends=[];durations=[]
    for index,row in enumerate(rows,1):
        if int(row['frame'])!=index: raise ValueError('raw frames skipped or reordered')
        end=float(row['end_ms']);duration=float(row['frame_ms'])
        if not math.isfinite(end) or not math.isfinite(duration) or end<=0 or duration<=0 or (ends and end<=ends[-1]):
            raise ValueError('invalid raw frame timing')
        ends.append(end);durations.append(duration)
    elapsed=data['elapsed_ms'];loop=data['frame_loop_ms'];drain=data['drain_ms']
    if not (0<ends[-1]<=loop<=elapsed and drain>=0 and abs(loop+drain-elapsed)<1e-5):
        raise ValueError('raw timeline/drain mismatch')
    if not math.isclose(data['fps'],len(rows)*1000/elapsed,rel_tol=1e-9): raise ValueError('FPS excludes elapsed wall time')
    ordered=sorted(durations)
    for name,p in (('frame_p95_ms',.95),('frame_p99_ms',.99)):
        if not math.isclose(data[name],ordered[int((len(rows)-1)*p)],rel_tol=1e-9):
            raise ValueError('reported frame percentile differs from raw frames')
    # Assign the final drain to the last completed frame. No slow tail is cut
    # from the full-run denominator. Windows describe submitted CPU frames,
    # with a bounded frames-in-flight lag, rather than GPU timestamp inverses.
    ends[-1]=elapsed
    windows=[]
    for quarter in range(4):
        begin=elapsed*quarter/4;end=elapsed*(quarter+1)/4
        count=sum(begin<value<=end for value in ends)
        windows.append({'begin_ms':begin,'end_ms':end,'frames':count,'fps':count*1000/(end-begin)})
    return {'raw_frames':len(rows),'windows':windows,'tail_fps':windows[-1]['fps'],'final_drain_included':True}


def paired_summary(records,names,modes,depths):
    comparisons=[]
    for mode,depth in itertools.product(modes,depths):
        for left,right in itertools.combinations(names,2):
            pairs={}
            for row in records:
                if row.get('passed') and row['mode']==mode and row['depth']==depth and row['configuration'] in (left,right):
                    pairs.setdefault(row['round'],{})[row['configuration']]=row
            pairs=[pair for pair in pairs.values() if set(pair)=={left,right}]
            if not pairs: continue
            ratios=[pair[left]['data']['fps']/pair[right]['data']['fps'] for pair in pairs]
            center,low,high=suite.bootstrap_ratio(ratios)
            entry={'mode':mode,'depth':depth,'left':left,'right':right,'pairs':len(pairs),
                   'fps_ratio':center,'ci95':[low,high],'left_faster':low is not None and low>1,'regressions':[]}
            tails=[pair[left].get('raw_summary',{}).get('tail_fps',0)/pair[right]['raw_summary']['tail_fps']
                   for pair in pairs if pair[left].get('raw_summary',{}).get('tail_fps',0)>0 and pair[right].get('raw_summary',{}).get('tail_fps',0)>0]
            if len(tails)==len(pairs):
                tail,tail_lo,tail_hi=suite.bootstrap_ratio(tails)
                entry['tail_fps_ratio']={'ratio':tail,'ci95':[tail_lo,tail_hi]}
                if tail_hi is not None and tail_hi<1/1.05: entry['regressions'].append('tail_fps')
            for metric in ('frame_p95_ms','frame_p99_ms'):
                center_p,lo,hi=suite.bootstrap_ratio([pair[left]['data'][metric]/pair[right]['data'][metric] for pair in pairs])
                entry[metric+'_ratio']={'ratio':center_p,'ci95':[lo,hi]}
                if lo is not None and lo>1.05: entry['regressions'].append(metric)
            entry['smaller_slowdowns']=[metric for metric in ('frame_p95_ms','frame_p99_ms')
                if entry[metric+'_ratio']['ci95'][0] is not None and 1<entry[metric+'_ratio']['ci95'][0]<=1.05]
            if high is not None and high<1/1.05: entry['regressions'].append('fps')
            comparisons.append(entry)
    return comparisons


def source_manifest():
    patterns=('Engine/**/*','tests/*.cpp','tests/*.h','tests/*.mm','tests/*.py','tools/*.py',
              'tools/compile_shaders.sh','cmake/**/*','templates/sonfener/**/*','CMakeLists.txt','CMakePresets.json')
    return {str(path.relative_to(suite.ROOT)):suite.sha256(path)
            for pattern in patterns for path in suite.ROOT.glob(pattern) if path.is_file()}


def clean_environment(gpu_timestamps=0):
    environment={key:value for key,value in os.environ.items() if not key.startswith(('MYENGINE_','MVK_CONFIG_')) and
                 key not in {'MTL_DEBUG_LAYER','MTL_SHADER_VALIDATION','VK_INSTANCE_LAYERS','VK_LAYER_VALIDATE_SYNC'}}
    environment['MYENGINE_GPU_TIMESTAMPS']=str(gpu_timestamps)
    return environment


def save(path,data):
    path.write_text(json.dumps(data,indent=2)+'\n')


def wait_nominal(out,key,timeout):
    deadline=time.monotonic()+timeout
    while True:
        state=suite.measurement_state()
        with (out/'states.jsonl').open('a') as file: file.write(json.dumps({'run':key,'phase':'before',**state})+'\n')
        error=suite.stable_power_error(state)
        if error: raise RuntimeError(error)
        if state.get('thermal_state')=='0': return state
        if state.get('thermal_state') not in {'1','2'}: raise RuntimeError('unknown/critical thermal state before '+key)
        if time.monotonic()>=deadline: raise RuntimeError('nominal start not reached before '+key)
        print(key,'waiting for nominal start; state',state['thermal_state'],flush=True)
        time.sleep(min(5,max(0,deadline-time.monotonic())))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build',type=Path,default=suite.ROOT/'build/mac-release')
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--protocol',choices=['nominal','sustained'],default='nominal')
    parser.add_argument('--configs',nargs='+',choices=list(CONFIGURATIONS),default=['vulkan-solid','metal'])
    parser.add_argument('--modes',nargs='+',choices=['static','moving','ysort'],default=['static'])
    parser.add_argument('--depths',nargs='+',type=int,choices=[1,2,3],default=[3])
    parser.add_argument('--rounds',type=int,default=6)
    parser.add_argument('--seconds',type=float,default=10)
    parser.add_argument('--frames',type=int,default=0,help='same timed work/trajectory on all devices; required for moving/ysort')
    parser.add_argument('--warmup',type=float,default=2)
    parser.add_argument('--cooldown-timeout',type=float,default=300,help='same nominal-start rule for every configuration')
    parser.add_argument('--pause-seconds',type=float,default=5)
    parser.add_argument('--gpu-timestamps',type=int,choices=[0,1],default=0,help='same GPU query policy for all backends; off by default for peak FPS')
    args=parser.parse_args()
    for name in ('configs','modes','depths'):
        if len(set(getattr(args,name)))!=len(getattr(args,name)): parser.error('duplicate '+name)
    if sys.platform!='darwin': parser.error('native Apple thermal protocol requires macOS')
    if len(args.configs)<2: parser.error('at least two configurations required')
    if not (1<=args.rounds<=30 and 0<=args.frames<=100000000): parser.error('invalid round/frame count')
    for value,minimum,maximum in ((args.seconds,.01,3600),(args.warmup,0,120),(args.cooldown_timeout,0,900),(args.pause_seconds,0,30)):
        if not math.isfinite(value) or not minimum<=value<=maximum: parser.error('invalid duration')
    if any(mode!='static' for mode in args.modes) and not args.frames: parser.error('moving/ysort require --frames for matched trajectories')
    out=args.out.resolve()
    if out.exists() and any(out.iterdir()): parser.error('output directory must be empty')
    binary=(args.build/'MyEngineFrontierBench').resolve();compare=(args.build/'MyEngineRenderBench').resolve()
    if not binary.is_file() or not compare.is_file(): parser.error('build FrontierBench and RenderBench first')
    out.mkdir(parents=True,exist_ok=True)
    environment=clean_environment(args.gpu_timestamps)
    environment['MYENGINE_PIPELINE_CACHE_DIR']=str(out/'pipeline-cache')
    configurations={name:{'backend':CONFIGURATIONS[name][0],'options':CONFIGURATIONS[name][1]} for name in args.configs}
    hashes={str(path):suite.sha256(path) for path in (binary,compare)};sources=source_manifest()
    metadata={'scope':'render_world_kernel','accepted':False,'protocol':args.protocol+'-thermal-v1',
              'args':{key:str(value) if isinstance(value,Path) else value for key,value in vars(args).items()},
              'configurations':configurations,'binary_sha256':hashes,'source_sha256':sources,'environment':suite.environment(),
              'render_environment':{key:value for key,value in environment.items() if key.startswith(('MYENGINE_','MVK_CONFIG_','VK_','MTL_'))},
              'policy':{'start_state':0,'nominal_states':[0],'sustained_states':[0,1,2],'critical_state':3,
                        'image_tolerance':0,'discard_slow_frames':False,'minimum_rounds':6,
                        'minimum_measured_seconds':120 if args.protocol=='sustained' else 10,
                        'minimum_warmup_seconds':2,'no_full_renderer_acceptance':True}}
    save(out/'metadata.json',metadata)
    records=[];images={};failures=[];image_checks=[]
    expected=args.rounds*len(args.modes)*len(args.depths)*len(args.configs)
    try:
        for rep in range(args.rounds):
            for mode,depth in itertools.product(args.modes,args.depths):
                # Alternating AB/BA pairs balance order without selecting runs
                # after seeing their FPS or thermal outcome.
                names=args.configs if rep%2==0 else list(reversed(args.configs))
                for name in names:
                    key=f'r{rep}-{mode}-d{depth}-{name}';backend,options=CONFIGURATIONS[name]
                    wait_nominal(out,key,args.cooldown_timeout)
                    destination=out/(key+'.json');thermal=out/(key+'-thermal.json');raw=out/(key+'-frames.csv')
                    shot=out/(key+'.png')
                    command=[binary,backend,'--out',destination,'--thermal-log',thermal,'--raw',raw,'--mode',mode,
                             '--depth',depth,'--seconds',args.seconds,'--warmup',args.warmup]
                    if args.frames: command+=['--frames',args.frames]
                    image_key=(mode,depth,name)
                    if image_key not in images: command+=['--shot',shot]
                    row={'round':rep,'mode':mode,'depth':depth,'configuration':name,'backend':backend,'passed':False}
                    records.append(row)
                    # A fixed-frame dynamic workload may take longer than a
                    # static one; timeout is recorded as failure, never skipped.
                    result=suite.execute(command,env={**environment,**options},timeout=max(180,args.seconds+args.warmup+120,args.frames/50+120))
                    (out/(key+'.log')).write_text(result.stdout+'\nSTDERR\n'+result.stderr)
                    after=suite.measurement_state()
                    with (out/'states.jsonl').open('a') as file: file.write(json.dumps({'run':key,'phase':'after',**after})+'\n')
                    if destination.is_file(): row['data']=json.loads(destination.read_text())
                    if thermal.is_file(): row['thermal']=json.loads(thermal.read_text())
                    error=suite.controlled_power_error(after) if args.protocol=='nominal' else suite.stable_power_error(after)
                    if not error and after.get('thermal_state') not in {'0','1','2'}: error='unknown/critical thermal state after measurement'
                    if error: row['error']=error
                    elif result.returncode: row['error']='benchmark exit '+str(result.returncode)
                    else:
                        data=row.get('data',{})
                        valid=(data.get('completed') is True and data.get('scope')=='render_world_kernel' and data.get('backend')==backend and
                               data.get('mode')==mode and data.get('width')==3840 and data.get('height')==2160 and
                               data.get('registered')==1000000 and data.get('visible')==100000 and data.get('requested_depth')==depth and
                               data.get('effective_depth')==(0 if backend=='opengl' else depth) and
                               data.get('frame_limit')==args.frames and data.get('timing_mode')==('fixed_frames' if args.frames else 'fixed_seconds') and
                               (not args.frames or data.get('frames')==args.frames and data.get('trajectory_first_tick')==1))
                        if not valid: row['error']='fixture/trajectory mismatch'
                        else:
                            row['error']=thermal_error(row.get('thermal',{}),args.protocol,data.get('frames'))
                            if not row['error']:
                                row['raw_summary']=read_raw(raw,data);row['passed']=True
                    if shot.is_file(): images[image_key]=shot
                    row['evidence_sha256']={path.name:suite.sha256(path) for path in (destination,thermal,raw,out/(key+'.log'),shot) if path.is_file()}
                    save(out/'runs.json',records)
                    print(key,'PASS' if row['passed'] else 'FAIL',row.get('data',{}).get('fps'),row.get('error') or '',flush=True)
                    if not row['passed']: raise RuntimeError(key+': '+str(row.get('error')))
                    if args.pause_seconds: time.sleep(args.pause_seconds)
    except (OSError,ValueError,RuntimeError,KeyError,subprocess.TimeoutExpired) as error:
        failures.append(str(error))
    except KeyboardInterrupt:
        failures.append('interrupted; partial evidence preserved')
    finally:
        save(out/'runs.json',records)
        for mode,depth in itertools.product(args.modes,args.depths):
            for left,right in itertools.combinations(args.configs,2):
                paths=[images.get((mode,depth,name)) for name in (left,right)]
                result=suite.execute([compare,'compare',*paths,'0']) if all(paths) else None
                image_checks.append({'mode':mode,'depth':depth,'left':left,'right':right,'tolerance':0,
                                     'passed':result is not None and result.returncode==0,'detail':result.stdout+result.stderr if result else 'missing capture'})
        unchanged=all(Path(path).is_file() and suite.sha256(Path(path))==digest for path,digest in hashes.items())
        sources_unchanged=source_manifest()==sources
        complete=len(records)==expected and all(row['passed'] for row in records)
        minimum=metadata['policy']['minimum_measured_seconds']*1000
        long_enough=bool(records) and all(row.get('data',{}).get('elapsed_ms',0)>=minimum for row in records)
        diagnostic=complete and not failures and unchanged and sources_unchanged and all(row['passed'] for row in image_checks)
        comparisons=paired_summary(records,args.configs,args.modes,args.depths)
        evidence={'scope':'render_world_kernel','accepted':False,'protocol':metadata['protocol'],
                  'diagnostic_passed':diagnostic,'comparison_eligible':diagnostic and long_enough and args.rounds>=6 and args.warmup>=2,
                  'coverage_complete':complete,'expected_runs':expected,'actual_runs':len(records),'failures':failures,
                  'binaries_unchanged':unchanged,'sources_unchanged':sources_unchanged,'duration_gate':long_enough,
                  'image_comparisons':image_checks,'comparisons':comparisons,
                  'limitations':['Kernel only; no full renderer or cross-platform acceptance.',
                                 'All fair/serious states retained by sustained protocol; nominal rejects them.',
                                 'Raw windows count CPU submitted frames; whole-run FPS includes the final GPU drain.']}
        save(out/'results.json',evidence)
    return 0 if evidence['diagnostic_passed'] else 1


if __name__=='__main__': raise SystemExit(main())
