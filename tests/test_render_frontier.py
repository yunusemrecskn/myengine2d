from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import frontier_measure as frontier


class KernelPairingTests(unittest.TestCase):
    @staticmethod
    def row(round_index,configuration,fps,backend='vulkan',mode='static',depth=3,passed=True):
        return {'round':round_index,'configuration':configuration,'backend':backend,'mode':mode,'depth':depth,
                'passed':passed,'data':{'fps':fps,'frame_p99_ms':1000/fps}}

    def test_pairing_uses_round_backend_mode_and_depth(self):
        rows=[]
        for round_index in range(3):
            for backend in ('vulkan','metal'):
                # Pooling unpaired averages would give the wrong ratio when
                # each repetition runs at a different system clock.
                speed=(round_index+1)*100
                rows += [self.row(round_index,'baseline',speed,backend),self.row(round_index,'current',speed*1.2,backend)]
        result=frontier.paired_results(list(reversed(rows)))
        self.assertEqual(result['pairs'],6)
        self.assertEqual(len(result['groups']),2)
        self.assertAlmostEqual(result['progress']['fps_ratio'],1.2)
        self.assertTrue(result['progress']['statistically_positive'])
        self.assertFalse(result['regressions'])

    def test_missing_or_failed_rows_cannot_make_pairs(self):
        baseline=self.row(0,'baseline',100)
        alternatives=[self.row(1,'current',200),self.row(0,'current',200,backend='metal'),
                      self.row(0,'current',200,mode='moving'),self.row(0,'current',200,depth=1),
                      self.row(0,'current',200,passed=False)]
        result=frontier.paired_results([baseline,*alternatives])
        self.assertEqual(result['pairs'],0)
        self.assertEqual(result['groups'],[])
        self.assertIsNone(result['progress'])

    def test_regression_is_preserved_for_submillisecond_frames(self):
        rows=[row for rep in range(3) for row in (self.row(rep,'baseline',10000),self.row(rep,'current',8000))]
        result=frontier.paired_results(rows)
        self.assertEqual({row['metric'] for row in result['regressions']},{'fps','frame_p99_ms'})
        self.assertAlmostEqual(result['progress']['fps_ratio'],.8)
        self.assertFalse(result['progress']['statistically_positive'])

    def test_aggregate_progress_cannot_hide_backend_regression(self):
        rows=[]
        for rep in range(3):
            rows += [self.row(rep,'baseline',100,'vulkan'),self.row(rep,'current',90,'vulkan'),
                     self.row(rep,'baseline',100,'metal'),self.row(rep,'current',200,'metal')]
        result=frontier.paired_results(rows)
        self.assertTrue(result['progress']['statistically_positive'])
        self.assertTrue(result['regressions'])
        self.assertTrue(all(row['backend']=='vulkan' for row in result['regressions']))

    def test_p95_regression_cannot_hide_behind_average_fps(self):
        rows=[]
        for rep in range(6):
            before=self.row(rep,'baseline',1000);after=self.row(rep,'current',1100)
            before['data']['frame_p95_ms']=1
            after['data']['frame_p95_ms']=1.2
            rows.extend((before,after))
        result=frontier.paired_results(rows)
        self.assertTrue(result['progress']['statistically_positive'])
        self.assertEqual({row['metric'] for row in result['regressions']},{'frame_p95_ms'})

    def test_candidate_options_accept_vulkan_experiments_and_reject_unknown_keys(self):
        options=frontier.suite.parse_experiment_overrides([
            'MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0','MYENGINE_VK_RETAINED_PACKET_CAP=25000'])
        self.assertEqual(options['MYENGINE_VK_RETAINED_PACKET_CAP'],'25000')
        with self.assertRaises(ValueError):
            frontier.suite.parse_experiment_overrides(['UNRELATED_SETTING=1'])


if __name__=='__main__': unittest.main()
