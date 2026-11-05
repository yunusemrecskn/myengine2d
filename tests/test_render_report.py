import importlib.util
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("render_suite", Path(__file__).resolve().parents[1]/"tools/render_suite.py")
suite = importlib.util.module_from_spec(spec)
spec.loader.exec_module(suite)


class RenderEvidenceTests(unittest.TestCase):
    def test_baseline_toggle_is_isolated_and_recordable(self):
        baseline=suite.parse_experiment_overrides(["MYENGINE_TILED_LIGHTS=0"])
        original={"MYENGINE_TILED_LIGHTS":"1","UNCHANGED":"yes"}
        self.assertEqual(suite.experiment_environment(original,"baseline-metal",baseline)["MYENGINE_TILED_LIGHTS"],"0")
        self.assertEqual(suite.experiment_environment(original,"current-metal",baseline),original)
        self.assertEqual(original["MYENGINE_TILED_LIGHTS"],"1")
        for invalid in ["MYENGINE_RHI=opengl","MYENGINE_TILED_LIGHTS=","TOKEN=secret"]:
            with self.assertRaises(ValueError): suite.parse_experiment_overrides([invalid])

    def test_coverage_matrix_does_not_replace_primary_gate(self):
        cases=suite.cases_for("coverage")
        self.assertEqual(len({c["key"] for c in cases}),len(cases))
        self.assertTrue(all(not c["primary"] for c in cases))
        self.assertTrue({"pan","ysort","churn","tileedit","hierarchy","particles","ui","overdraw"} <= {c["scenario"] for c in cases})
        self.assertTrue(any(c["width"]%2 and c["scenario"]=="glow" for c in cases))
        self.assertTrue(any(c["present"] for c in cases))
        self.assertEqual(suite.defaults_for("coverage")["max_seconds"],120)
        self.assertEqual(len(suite.cases_for("quick")),6)

    def test_quick_protocol_is_bounded_and_keeps_motion(self):
        limits=suite.defaults_for("quick")
        cases=suite.cases_for("quick")
        self.assertEqual(limits["reps"],3)
        self.assertEqual(limits["max_seconds"],300)
        self.assertEqual(len(cases),6)
        self.assertIn(suite.case("moving",100000),cases)
        self.assertLess(len(cases)*6*limits["reps"]*(limits["seconds"]+limits["warmup_seconds"]),150)
        self.assertEqual(suite.defaults_for("proof")["seconds"],10)
        self.assertEqual(suite.defaults_for("smoke")["seconds"],0)
        self.assertEqual(suite.defaults_for("gpu")["reps"],3)

    def test_quick_acceptance_is_scoped_and_needs_three_rounds(self):
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)
            plan={**suite.defaults_for("quick"),"profile":"quick","cases":[suite.case("moving",100000)],
                  "configurations":["current-opengl","current-metal"],"backends":["opengl","metal"]}
            rows=[]
            for rep in range(3):
                for config,value in [("current-opengl",2.0),("current-metal",1.4)]:
                    rows.append({"case":plan["cases"][0]["key"],"configuration":config,"round":rep,
                                 "result":{"frames":360,"frame_avg_ms":value,"frame_p95_ms":value,"frame_p99_ms":value}})
            (out/"environment.json").write_text(json.dumps({"plan":plan}))
            (out/"runs.jsonl").write_text("\n".join(map(json.dumps,rows)))
            result=suite.report(out)
            self.assertTrue(result["accepted"])
            self.assertTrue(result["quick_protocol"])
            self.assertEqual(result["regression_checks"],0)
            self.assertIn("gerileme denetimi yapılmadı",(out/"report.md").read_text())
            self.assertFalse(result["long_protocol"])
            self.assertEqual(result["acceptance_scope"],"quick")
            plan["reps"]=2
            (out/"environment.json").write_text(json.dumps({"plan":plan}))
            (out/"runs.jsonl").write_text("\n".join(json.dumps(r) for r in rows if r["round"]<2))
            self.assertIsNone(suite.report(out)["accepted"])

    def test_each_scene_gate_and_design_target_are_separate(self):
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)
            plan={**suite.defaults_for("quick"),"profile":"quick","acceptance_version":3,
                  "cases":suite.cases_for("quick"),"configurations":["current-opengl","current-metal"],
                  "backends":["opengl","metal"]}
            rows=[]
            for c in plan["cases"]:
                for rep in range(3):
                    for config,value in [("current-opengl",2.0),("current-metal",1.2)]:
                        rows.append({"case":c["key"],"configuration":config,"round":rep,
                                     "result":{"frames":360,"frame_avg_ms":value,"frame_p95_ms":value,"frame_p99_ms":value}})
            def result():
                (out/"environment.json").write_text(json.dumps({"plan":plan}))
                (out/"runs.jsonl").write_text("\n".join(map(json.dumps,rows)))
                return suite.report(out)
            self.assertTrue(result()["accepted"])
            self.assertEqual(result()["performance_tier"],"minimum")
            glow=suite.case("glow")["key"]
            for r in rows:
                if r["configuration"]=="current-metal" and r["case"]==glow:r["result"]["frame_avg_ms"]=1.95
            self.assertFalse(result()["accepted"])
            for r in rows:
                if r["configuration"]=="current-metal":r["result"]["frame_avg_ms"]=.8
            self.assertEqual(result()["performance_tier"],"design_target")
            self.assertTrue(result()["design_achieved"])
            plan["cases"]=[suite.case("moving",100000)]
            rows[:]=[r for r in rows if r["case"]==plan["cases"][0]["key"]]
            self.assertIsNone(result()["accepted"])

    def test_broad_gate_detects_mean_regression_without_tail_regression(self):
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)
            plan={**suite.defaults_for("quick"),"profile":"quick","acceptance_version":3,
                  "cases":[suite.case("static")],"configurations":["baseline-opengl","current-opengl"],"backends":["opengl"]}
            rows=[]
            for rep in range(3):
                for config,avg in [("baseline-opengl",1.0),("current-opengl",1.06)]:
                    rows.append({"case":plan["cases"][0]["key"],"configuration":config,"round":rep,
                                 "result":{"frames":360,"frame_avg_ms":avg,"frame_p95_ms":1.1,"frame_p99_ms":1.2}})
            (out/"environment.json").write_text(json.dumps({"plan":plan}))
            (out/"runs.jsonl").write_text("\n".join(map(json.dumps,rows)))
            self.assertEqual([r["metric"] for r in suite.report(out)["regressions"]],["frame_avg_ms"])

    def test_text_tolerance_only_relaxes_cross_backend(self):
        self.assertEqual(suite.image_tolerance("text","current-opengl","current-metal"),2)
        self.assertEqual(suite.image_tolerance("text","baseline-metal","current-metal"),1)
        self.assertEqual(suite.image_tolerance("static","current-opengl","current-metal"),1)

    def test_fast_average_cannot_hide_slower_motion(self):
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)
            cases=[suite.case("moving",100000),suite.case("multitex")]
            plan={**suite.defaults_for("quick"),"profile":"quick","cases":cases,
                  "configurations":["current-opengl","current-metal"],"backends":["opengl","metal"]}
            rows=[]
            for rep in range(3):
                for c in cases:
                    for config,value in [("current-opengl",2.0),("current-metal",2.1 if c["scenario"]=="moving" else .3)]:
                        rows.append({"case":c["key"],"configuration":config,"round":rep,
                                     "result":{"frames":360,"frame_avg_ms":value,"frame_p95_ms":value,"frame_p99_ms":value}})
            (out/"environment.json").write_text(json.dumps({"plan":plan}))
            (out/"runs.jsonl").write_text("\n".join(map(json.dumps,rows)))
            result=suite.report(out)
            self.assertGreater(result["aggregates"]["current-opengl/current-metal"]["ratio"],1.2)
            self.assertFalse(result["accepted"])
            self.assertFalse(next(iter(result["motion_targets"].values()))["passed"])

    def test_power_change_rejects_measurement(self):
        with patch.object(suite.sys, "platform", "darwin"):
            state={"power":"Now drawing from 'AC Power'", "low_power":" lowpowermode 0","thermal_state":"0"}
            self.assertIsNone(suite.controlled_power_error(state))
            self.assertIsNotNone(suite.controlled_power_error({**state,"power":"Battery Power"}))
            self.assertIsNotNone(suite.controlled_power_error({**state,"power":"Now drawing from 'AC Power'\n75%; discharging; 5:19 remaining"}))
            self.assertIsNone(suite.controlled_power_error({**state,"power":"Now drawing from 'AC Power'\n75%; charging; 0:30 remaining"}))
            self.assertIsNotNone(suite.controlled_power_error({**state,"low_power":"lowpowermode 1"}))
            self.assertIsNotNone(suite.controlled_power_error({**state,"low_power":"unavailable"}))
            self.assertIsNotNone(suite.controlled_power_error({**state,"thermal_state":"2"}))
            self.assertIsNotNone(suite.controlled_power_error({**state,"thermal_state":"1"}))
            self.assertIsNotNone(suite.controlled_power_error({**state,"thermal_state":"3"}))
            self.assertIsNotNone(suite.controlled_power_error({**state,"thermal_state":"unavailable"}))
            self.assertIsNotNone(suite.controlled_power_error({key:value for key,value in state.items() if key!="thermal_state"}))
            self.assertIsNone(suite.controlled_power_error({**state,"thermal_state":"0"}))

    def test_per_run_conditions_record_and_reject_thermal_change(self):
        good={"power":"AC Power", "low_power":"lowpowermode 0","thermal_state":"0"}
        with tempfile.TemporaryDirectory() as name,patch.object(suite.sys,"platform","darwin"):
            path=Path(name)/'states.jsonl'
            with patch.object(suite,"measurement_state",side_effect=[good,{**good,"thermal_state":"1"}]):
                self.assertEqual(suite.record_measurement_state(path,'case-current-0','before'),good)
                with self.assertRaisesRegex(RuntimeError,'nominal thermal pressure.*after'):
                    suite.record_measurement_state(path,'case-current-0','after')
            records=[json.loads(line) for line in path.read_text().splitlines()]
            self.assertEqual([row['phase'] for row in records],['before','after'])
            self.assertIsNone(records[0]['conditions_error'])
            self.assertIsNotNone(records[1]['conditions_error'])

    def test_kernel_runner_rejects_fair_pressure_before_gpu_work(self):
        spec=importlib.util.spec_from_file_location("frontier_measure",Path(__file__).resolve().parents[1]/"tools/frontier_measure.py")
        runner=importlib.util.module_from_spec(spec)
        with patch.dict(suite.sys.modules,{"render_suite":suite}): spec.loader.exec_module(runner)
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)/'must-not-start'
            state={"power":"AC Power","low_power":"lowpowermode 0","thermal_state":"1"}
            with patch.object(suite.sys,"platform","darwin"),patch.object(suite,"measurement_state",return_value=state),\
                 patch.object(suite,"execute") as execute,patch.object(suite.sys,"argv",["frontier_measure.py","--out",str(out)]),\
                 contextlib.redirect_stderr(io.StringIO()) as errors:
                with self.assertRaises(SystemExit): runner.main()
            self.assertIn('nominal thermal pressure',errors.getvalue());execute.assert_not_called()
            self.assertFalse(out.exists())

    def test_kernel_runner_rejects_battery_before_starting_any_benchmark(self):
        spec=importlib.util.spec_from_file_location("frontier_measure",Path(__file__).resolve().parents[1]/"tools/frontier_measure.py")
        runner=importlib.util.module_from_spec(spec)
        with patch.dict(suite.sys.modules,{"render_suite":suite}): spec.loader.exec_module(runner)
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)/'must-not-start'
            state={"power":"Battery Power","low_power":"lowpowermode 0"}
            with patch.object(suite.sys,"platform","darwin"),patch.object(suite,"measurement_state",return_value=state),\
                 patch.object(suite,"execute") as execute,patch.object(suite.sys,"argv",["frontier_measure.py","--out",str(out)]),\
                 contextlib.redirect_stderr(io.StringIO()) as errors:
                with self.assertRaises(SystemExit) as stopped: runner.main()
            self.assertNotEqual(stopped.exception.code,0)
            self.assertIn('AC power',errors.getvalue())
            execute.assert_not_called()
            self.assertFalse(out.exists())

    def test_constant_paired_ratio(self):
        center, low, high = suite.bootstrap_ratio([1.5]*6, 1000)
        self.assertAlmostEqual(center,1.5)
        self.assertAlmostEqual(low,1.5)
        self.assertAlmostEqual(high,1.5)

    def test_uncertainty_not_hidden(self):
        center, low, high = suite.bootstrap_ratio([.5,2.0,.5,2.0,.5,2.0], 1000)
        self.assertAlmostEqual(center,1)
        self.assertLess(low,1)
        self.assertGreater(high,1)
        self.assertEqual(suite.bootstrap_ratio([2])[1:],(None,None))
        with self.assertRaises(ValueError): suite.bootstrap_ratio([0,1])

    def test_missing_or_duplicate_round_is_incomplete(self):
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)
            plan={"cases":[suite.case("static")],"configurations":["current-opengl"],"backends":["opengl"],"reps":2,
                  "frames":1200,"seconds":10,"warmup":120,"warmup_seconds":2}
            (out/"environment.json").write_text(json.dumps({"plan":plan}))
            row={"case":plan["cases"][0]["key"],"configuration":"current-opengl","round":0,
                 "result":{"frames":1200,"frame_avg_ms":1,"frame_p95_ms":1.1,"frame_p99_ms":1.2}}
            (out/"runs.jsonl").write_text(json.dumps(row)+"\n"+json.dumps(row)+"\n")
            self.assertFalse(suite.report(out)["complete"])
            row["round"]=1
            with (out/"runs.jsonl").open("w") as stream:
                for rep in [0,1]: row["round"]=rep; stream.write(json.dumps(row)+"\n")
            self.assertTrue(suite.report(out)["complete"])

    def test_regression_threshold_uses_ms_and_repetition(self):
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)
            plan={"cases":[suite.case("static")],"configurations":["baseline-opengl","current-opengl"],"backends":["opengl"],
                  "reps":6,"frames":1200,"seconds":10,"warmup":120,"warmup_seconds":2}
            (out/"environment.json").write_text(json.dumps({"plan":plan}))
            rows=[]
            for rep in range(6):
                for config, value in [("baseline-opengl",1.0),("current-opengl",1.3)]:
                    rows.append({"case":plan["cases"][0]["key"],"configuration":config,"round":rep,
                                 "result":{"frames":1200,"frame_avg_ms":value,"frame_p95_ms":value,"frame_p99_ms":value}})
            (out/"runs.jsonl").write_text("\n".join(map(json.dumps,rows)))
            result=suite.report(out)
            self.assertTrue(result["complete"])
            self.assertEqual(len(result["regressions"]),2)
            self.assertEqual(result["regression_checks"],2)
            self.assertLess(result["aggregates"]["baseline-opengl/current-opengl"]["ratio"],1)
            (out/"runs.jsonl").write_text("\n".join(json.dumps(r) for r in rows if r["round"]==0))
            self.assertFalse(suite.report(out)["regressions"]) # One pair is only a signal, not repeated evidence.

    def test_collection_success_is_not_performance_acceptance(self):
        with tempfile.TemporaryDirectory() as name:
            out=Path(name)
            plan={"cases":[suite.case("static")],"configurations":["current-opengl","current-metal","baseline-metal"],
                  "backends":["opengl","metal"],"reps":6,"frames":1200,"seconds":10,"warmup":120,"warmup_seconds":2}
            rows=[]
            for rep in range(6):
                for config,value in [("current-opengl",2.0),("current-metal",1.4),("baseline-metal",1.0)]:
                    rows.append({"case":plan["cases"][0]["key"],"configuration":config,"round":rep,
                                 "result":{"frames":1200,"frame_avg_ms":value,"frame_p95_ms":value,"frame_p99_ms":value}})
            (out/"environment.json").write_text(json.dumps({"plan":plan}))
            (out/"runs.jsonl").write_text("\n".join(map(json.dumps,rows)))
            result=suite.report(out)
            self.assertTrue(result["complete"])
            self.assertFalse(result["accepted"]) # Fast versus GL, but regresses against its own baseline.
            plan["configurations"].remove("baseline-metal")
            (out/"environment.json").write_text(json.dumps({"plan":plan}))
            (out/"runs.jsonl").write_text("\n".join(json.dumps(r) for r in rows if r["configuration"]!="baseline-metal"))
            self.assertTrue(suite.report(out)["accepted"])


if __name__=="__main__": unittest.main()
