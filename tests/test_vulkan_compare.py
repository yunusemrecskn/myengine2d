from pathlib import Path
import csv
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import vulkan_compare as compare


class ThermalEvidenceTests(unittest.TestCase):
    @staticmethod
    def trace(states):
        return {'source':'NSProcessInfo.thermalState','completed':True,'samples':[
            {'elapsed_ms':index*1000,'submitted_frame':index*10,'phase':'measurement','state':state}
            for index,state in enumerate(states)]}

    def test_sustained_keeps_fair_and_serious_nominal_rejects_them(self):
        trace=self.trace([0,1,2,1])
        self.assertIsNone(compare.thermal_error(trace,'sustained',30))
        self.assertIsNotNone(compare.thermal_error(trace,'nominal',30))

    def test_unknown_critical_partial_and_missing_frames_cannot_pass(self):
        for states in ([0,-1],[0,3],[0,True]):
            self.assertIsNotNone(compare.thermal_error(self.trace(states),'sustained',10))
        trace=self.trace([0,0]);trace['completed']=False
        self.assertIsNotNone(compare.thermal_error(trace,'nominal',10))
        self.assertIsNotNone(compare.thermal_error(self.trace([0,0]),'nominal',11))

    def test_sampling_gaps_and_reversed_frames_cannot_hide_pressure(self):
        trace=self.trace([0,0,0]);trace['samples'][1]['elapsed_ms']=1900
        self.assertIsNotNone(compare.thermal_error(trace,'nominal',20))
        trace=self.trace([0,0,0]);trace['samples'][1]['submitted_frame']=30
        self.assertIsNotNone(compare.thermal_error(trace,'nominal',20))


class RawEvidenceTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/'frames.csv'
        self.rows=[{'frame':i+1,'end_ms':i+1,'frame_ms':1} for i in range(4)]
        self.data={'frames':4,'elapsed_ms':8,'frame_loop_ms':4,'drain_ms':4,'fps':500,'frame_p95_ms':1,'frame_p99_ms':1}

    def write(self):
        with self.path.open('w') as file:
            writer=csv.DictWriter(file,fieldnames=['frame','end_ms','frame_ms']);writer.writeheader();writer.writerows(self.rows)

    def test_drain_is_in_full_denominator_and_last_window(self):
        self.write();data=compare.read_raw(self.path,self.data)
        self.assertTrue(data['final_drain_included'])
        self.assertEqual(sum(window['frames'] for window in data['windows']),4)
        self.assertEqual(data['tail_fps'],500)

    def test_missing_or_reordered_slow_frames_rejected(self):
        self.rows.pop(1);self.write()
        with self.assertRaises(ValueError): compare.read_raw(self.path,self.data)
        self.rows.insert(1,{'frame':3,'end_ms':2,'frame_ms':1});self.write()
        with self.assertRaises(ValueError): compare.read_raw(self.path,self.data)

    def test_omitting_drain_or_misreporting_percentiles_rejected(self):
        self.write()
        for key,value in (('fps',1000),('frame_p99_ms',.5),('drain_ms',0)):
            with self.assertRaises(ValueError): compare.read_raw(self.path,{**self.data,key:value})


class PairingTests(unittest.TestCase):
    def test_measurement_flags_are_equal_and_vulkan_toggles_do_not_slow_metal(self):
        with patch.dict(compare.os.environ,{'MYENGINE_VK_SOLID_SPRITES':'1','MYENGINE_FRAMES_IN_FLIGHT':'1',
            'MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS':'0','MTL_DEBUG_LAYER':'1'},clear=True):
            environment=compare.clean_environment(0)
        self.assertEqual(environment,{'MYENGINE_GPU_TIMESTAMPS':'0'})
        self.assertEqual(compare.CONFIGURATIONS['metal'],('metal',{}))
        self.assertEqual(compare.CONFIGURATIONS['opengl'],('opengl',{}))

    def test_sustained_average_gain_cannot_hide_a_slow_last_quarter(self):
        rows=[]
        for rep in range(6):
            for name,fps,tail in [('vulkan-solid',1200,800),('metal',1000,1000)]:
                rows.append({'passed':True,'round':rep,'mode':'static','depth':3,'configuration':name,
                             'data':{'fps':fps,'frame_p95_ms':1,'frame_p99_ms':1},'raw_summary':{'tail_fps':tail}})
        result=compare.paired_summary(rows,['vulkan-solid','metal'],['static'],[3])[0]
        self.assertTrue(result['left_faster'])
        self.assertAlmostEqual(result['tail_fps_ratio']['ratio'],.8)
        self.assertEqual(result['regressions'],['tail_fps'])

    def test_metals_slow_tails_are_compared_by_matched_round(self):
        rows=[]
        for rep in range(6):
            for name,fps,p99 in [('vulkan-solid',1100,1.2),('metal',1000,1)]:
                rows.append({'passed':True,'round':rep,'mode':'static','depth':3,'configuration':name,
                             'data':{'fps':fps*(rep+1),'frame_p95_ms':1,'frame_p99_ms':p99}})
        result=compare.paired_summary(list(reversed(rows)),['vulkan-solid','metal'],['static'],[3])[0]
        self.assertEqual(result['pairs'],6)
        self.assertAlmostEqual(result['fps_ratio'],1.1)
        self.assertTrue(result['left_faster'])
        self.assertEqual(result['regressions'],['frame_p99_ms'])

    def test_failed_different_case_and_unpaired_round_do_not_make_gain(self):
        rows=[{'passed':True,'round':0,'mode':'static','depth':3,'configuration':'metal','data':{'fps':1000}}]
        for mode,depth,rep,passed in [('moving',3,0,True),('static',2,0,True),('static',3,1,True),('static',3,0,False)]:
            rows.append({'passed':passed,'round':rep,'mode':mode,'depth':depth,'configuration':'vulkan-solid','data':{'fps':2000}})
        self.assertEqual(compare.paired_summary(rows,['vulkan-solid','metal'],['static'],[3]),[])


if __name__=='__main__': unittest.main()
