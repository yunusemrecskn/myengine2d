#!/usr/bin/env python3
"""V2 kernel diagnostic matrix; never substitutes for full renderer acceptance."""
import argparse
import itertools
import json
import math
import os
from pathlib import Path
import random
import statistics
import re
import time

import render_suite as suite


def paired_results(records):
    """Pair by round/workload/backend/depth; never compare unpaired averages."""
    runs={}
    for row in records:
        if row['passed']:
            key=(row['round'],row['mode'],row['depth'],row['backend'])
            runs.setdefault(key,{})[row['configuration']]=row['data']
    groups={};rounds={}
    for (round_index,mode,depth,backend),pair in runs.items():
        if set(pair)!={'baseline','current'}: continue
        before,after=pair['baseline'],pair['current'];gain=after['fps']/before['fps']
        groups.setdefault((mode,depth,backend),[]).append((before,after))
        rounds.setdefault(round_index,[]).append(gain)
    comparisons=[];regressions=[]
    for (mode,depth,backend),pairs in sorted(groups.items()):
        gains=[after['fps']/before['fps'] for before,after in pairs]
        center,low,high=suite.bootstrap_ratio(gains)
        entry={'mode':mode,'depth':depth,'backend':backend,'pairs':len(pairs),'fps_ratio':center,'ci95':[low,high]}
        for metric in ('fps','frame_p95_ms','frame_p99_ms'):
            ratios=[before['fps']/after['fps'] if metric=='fps' else after[metric]/before[metric]
                    for before,after in pairs if before.get(metric,-1)>0 and after.get(metric,-1)>0]
            if len(ratios)>=3:
                ratio,lo,hi=suite.bootstrap_ratio(ratios)
                if lo>1.05: regressions.append({**entry,'metric':metric,'time_ratio':ratio,'time_ci95':[lo,hi]})
        comparisons.append(entry)
    progress=None
    if len(rounds)>=3:
        ratios=[math.exp(statistics.mean(math.log(value) for value in values)) for values in rounds.values()]
        center,low,high=suite.bootstrap_ratio(ratios)
        progress={'rounds':len(ratios),'fps_ratio':center,'ci95':[low,high],'statistically_positive':low>1}
    return {'pairs':sum(len(values) for values in groups.values()),'groups':comparisons,'regressions':regressions,'progress':progress}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build',type=Path,default=suite.ROOT/'build/mac-release')
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--rounds',type=int,default=3)
    parser.add_argument('--seconds',type=float,default=10)
    parser.add_argument('--warmup',type=float,default=2)
    parser.add_argument('--depths',type=int,nargs='+',choices=[1,2,3],default=[1,2,3])
    parser.add_argument('--modes',nargs='+',choices=['static','moving','ysort'],default=['static','moving','ysort'])
    parser.add_argument('--backends',nargs='+',choices=['metal','opengl','vulkan'],default=['metal','opengl','vulkan'])
    parser.add_argument('--changed',type=int,default=1000)
    parser.add_argument('--baseline',type=Path,help='frozen FrontierBench binary for paired before/after diagnostics')
    parser.add_argument('--baseline-source',type=Path,help='source SHA manifest associated with the frozen baseline')
    parser.add_argument('--pause-seconds',type=float,default=0,help='fixed cooldown between runs; conditions gates remain mandatory')
    parser.add_argument('--current-option',action='append',default=[],help='apply KEY=VALUE only to the candidate, not the frozen baseline')
    args=parser.parse_args()
    try: current_options=suite.parse_experiment_overrides(args.current_option)
    except ValueError as error: parser.error(str(error))
    if not math.isfinite(args.pause_seconds) or not 0<=args.pause_seconds<=30: parser.error('pause seconds must be within 0..30')
    if args.rounds<1 or args.rounds>30 or not math.isfinite(args.seconds) or args.seconds<=0 or not math.isfinite(args.warmup) or args.warmup<0:
        parser.error('invalid measurement duration/rounds')
    if args.changed<0 or args.changed>100000: parser.error('changed count must be within the visible fixture')
    if bool(args.baseline)!=bool(args.baseline_source): parser.error('--baseline and --baseline-source are required together')
    for name in ('depths','modes','backends'):
        values=getattr(args,name)
        if len(values)!=len(set(values)): parser.error('duplicate '+name)
    start_state=suite.measurement_state()
    error=suite.controlled_power_error(start_state)
    if error: parser.error(error)
    out=args.out.resolve()
    if out.exists() and any(out.iterdir()): parser.error('output directory must be empty')
    out.mkdir(parents=True,exist_ok=True)
    binary=(args.build/'MyEngineFrontierBench').resolve()
    compare=(args.build/'MyEngineRenderBench').resolve()
    if not binary.is_file() or not compare.is_file(): parser.error('build FrontierBench and RenderBench first')
    configurations={'current':binary};baseline_source=None
    if args.baseline:
        baseline=args.baseline.resolve()
        if not baseline.is_file() or baseline==binary: parser.error('baseline must be a separate frozen binary')
        try: baseline_source=json.loads(args.baseline_source.read_text())
        except (OSError,ValueError) as error: parser.error('cannot read baseline source manifest: '+str(error))
        if not isinstance(baseline_source,dict) or not baseline_source or any(
            not isinstance(path,str) or not isinstance(digest,str) or not re.fullmatch('[0-9a-f]{64}',digest)
            for path,digest in baseline_source.items()): parser.error('invalid baseline source manifest')
        configurations['baseline']=baseline
    hashes={str(path):suite.sha256(path) for path in (*configurations.values(),compare)}
    source={str(path.relative_to(suite.ROOT)):suite.sha256(path) for pattern in ('Engine/**/*','tests/*.cpp','tools/frontier_measure.py','tools/render_suite.py','CMakeLists.txt')
            for path in suite.ROOT.glob(pattern) if path.is_file()}
    environment=os.environ.copy()
    for key in ('MYENGINE_FRAMES_IN_FLIGHT','MYENGINE_VK_FRAMES_IN_FLIGHT'):
        environment.pop(key,None)
    environment['MYENGINE_GPU_TIMESTAMPS']='1'
    current_environment={**environment,**current_options}
    metadata={'scope':'render_world_kernel','accepted':False,'args':{k:str(v) if isinstance(v,Path) else v for k,v in vars(args).items()},
              'conditions_protocol':'per-run AC/non-discharging/low-power-off/nominal-thermal-v1',
              'binary_sha256':hashes,'source_sha256':source,'environment':suite.environment(),'initial_measurement_state':start_state,
              'current_options':current_options,'configurations':{name:str(path) for name,path in configurations.items()},'baseline_source_sha256':baseline_source,
              'baseline_source_manifest_sha256':suite.sha256(args.baseline_source) if args.baseline_source else None,
              'render_options':{key:environment[key] for key in ('MYENGINE_GPU_TIMESTAMPS','MYENGINE_VK_FLOAT16','MYENGINE_VK_NO_FLOAT16',
                    'MYENGINE_Y_SORT','MYENGINE_VK_HALF_IO','MYENGINE_VK_DESCRIPTOR_MODE','MYENGINE_VK_INDEXED_MODE','MYENGINE_VK_DEVICE_LOCAL_STREAMS','MYENGINE_VK_BUFFER_POOL','MYENGINE_GL_RANGE_UPLOADS') if key in environment}}
    (out/'metadata.json').write_text(json.dumps(metadata,indent=2)+'\n')
    records=[];shots={};failed=False
    cases=list(itertools.product(args.modes,args.depths));random.Random(20261027).shuffle(cases)
    for round_index in range(args.rounds):
        for case_index,(mode,depth) in enumerate(cases):
            rotate=(round_index+case_index)%len(args.backends)
            backends=args.backends[rotate:]+args.backends[:rotate]
            for backend in backends:
                names=list(configurations)
                if (round_index+case_index+args.backends.index(backend))%2: names.reverse()
                for configuration in names:
                    key=f'r{round_index}-{mode}-d{depth}-{backend}-{configuration}'
                    destination=out/(key+'.json')
                    command=[configurations[configuration],backend,'--out',destination,'--mode',mode,'--depth',depth,'--seconds',args.seconds,'--warmup',args.warmup,'--changed',args.changed]
                    shot=out/(f'{mode}-{backend}-{configuration}.png');shot_key=(mode,backend,configuration)
                    if shot_key not in shots: command+=['--shot',shot]
                    before=suite.measurement_state()
                    with (out/'states.jsonl').open('a') as states:
                        states.write(json.dumps({'run':key,'phase':'before',**before})+'\n')
                    error=suite.controlled_power_error(before)
                    if error: raise RuntimeError(error+' before '+key)
                    result=suite.execute(command,env=current_environment if configuration=='current' else environment,timeout=max(180,args.seconds+args.warmup+90))
                    (out/(key+'.log')).write_text(result.stdout+'\nSTDERR\n'+result.stderr)
                    after=suite.measurement_state()
                    with (out/'states.jsonl').open('a') as states:
                        states.write(json.dumps({'run':key,'phase':'after',**after})+'\n')
                    error=suite.controlled_power_error(after)
                    if error: raise RuntimeError(error+' after '+key)
                    record={'round':round_index,'mode':mode,'depth':depth,'backend':backend,'configuration':configuration,'passed':result.returncode==0}
                    if record['passed']:
                        data=json.loads(destination.read_text())
                        valid=(data.get('scope')=='render_world_kernel' and data.get('backend')==backend and data.get('mode')==mode and
                               data.get('requested_depth')==depth and data.get('width')==3840 and data.get('height')==2160 and
                               data.get('registered')==1000000 and data.get('visible')==100000 and data.get('frames',0)>0 and
                               data.get('changed')==(0 if mode=='static' else args.changed) and
                               type(data.get('fps')) in (float,int) and math.isfinite(data['fps']) and data['fps']>0 and
                               type(data.get('frame_p99_ms')) in (float,int) and math.isfinite(data['frame_p99_ms']) and data['frame_p99_ms']>0 and
                               data.get('effective_depth')==(0 if backend=='opengl' else depth))
                        record['passed']=bool(valid);record['data']=data
                        if shot.is_file(): shots[shot_key]=shot
                    failed|=not record['passed'];records.append(record)
                    (out/'runs.json').write_text(json.dumps(records,indent=2)+'\n')
                    print(key,'PASS' if record['passed'] else 'FAIL',record.get('data',{}).get('fps',''),flush=True)
                    if args.pause_seconds: time.sleep(args.pause_seconds)
    comparisons=[]
    for mode in args.modes:
        image_pairs=[((left,'current'),(right,'current')) for left,right in itertools.combinations(args.backends,2)]
        if args.baseline: image_pairs += [((backend,'baseline'),(backend,'current')) for backend in args.backends]
        for left,right in image_pairs:
            paths=[shots.get((mode,*key)) for key in (left,right)]
            result=suite.execute([compare,'compare',*paths,'0']) if all(paths) else None
            passed=result is not None and result.returncode==0
            comparisons.append({'mode':mode,'left':left,'right':right,'tolerance':0,'passed':passed,
                                'log':result.stdout+result.stderr if result else 'missing capture'})
            failed|=not passed
    summaries=[]
    for mode,depth,backend,configuration in itertools.product(args.modes,args.depths,args.backends,configurations):
        rows=[row['data'] for row in records if row['passed'] and (row['mode'],row['depth'],row['backend'],row['configuration'])==(mode,depth,backend,configuration)]
        if len(rows)==args.rounds:
            summaries.append({'mode':mode,'depth':depth,'backend':backend,'configuration':configuration,'rounds':len(rows),
                              'fps_geomean':math.exp(statistics.mean(math.log(row['fps']) for row in rows)),
                              'frame_p99_ms_median':statistics.median(row['frame_p99_ms'] for row in rows),
                              'upload_bytes_per_frame_median':statistics.median(row['upload_bytes_per_frame'] for row in rows),
                              'minimum_fps':min(row['fps'] for row in rows)})
    unchanged=all(path.is_file() and suite.sha256(path)==digest for name,digest in hashes.items() for path in (Path(name),))
    sources_unchanged=all((suite.ROOT/path).is_file() and suite.sha256(suite.ROOT/path)==digest for path,digest in source.items())
    baseline_manifest_unchanged=(not args.baseline_source or args.baseline_source.is_file() and
        suite.sha256(args.baseline_source)==metadata['baseline_source_manifest_sha256'])
    expected=args.rounds*len(args.modes)*len(args.depths)*len(args.backends)*len(configurations)
    expected_keys=set(itertools.product(range(args.rounds),args.modes,args.depths,args.backends,configurations))
    actual_keys={(row['round'],row['mode'],row['depth'],row['backend'],row['configuration']) for row in records}
    complete=len(records)==expected and actual_keys==expected_keys and len(summaries)==len(args.modes)*len(args.depths)*len(args.backends)*len(configurations)
    paired=paired_results(records) if args.baseline else None
    evidence={'scope':'render_world_kernel','accepted':False,'diagnostic_passed':not failed and unchanged and sources_unchanged and baseline_manifest_unchanged and complete,
              'binaries_unchanged':unchanged,'sources_unchanged':sources_unchanged,'coverage_complete':complete,'expected_runs':expected,
              'baseline_manifest_unchanged':baseline_manifest_unchanged,
              'actual_runs':len(records),'image_comparisons':comparisons,'summary':summaries,
              'paired_comparison':paired,
              'limitations':['Kernel only: excludes ECS, text, UI, lights and postprocess.','Single-machine measurements are not native cross-platform acceptance.',
                            'Equal-duration dynamic kernel runs can execute different frame counts; captures use a fixed state.',
                            'Readback requests are not exercised in this FPS workload.']}
    (out/'results.json').write_text(json.dumps(evidence,indent=2)+'\n')
    return 0 if evidence['diagnostic_passed'] else 1


if __name__=='__main__':
    raise SystemExit(main())
