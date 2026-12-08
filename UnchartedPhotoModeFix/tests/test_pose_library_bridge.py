"""Exercise the production Windows pipe and the manager's embedded interpreter.

Only the backend is simulated here. Native application is tested separately by
body_pose_runtime_tests; this suite must not be cited as an in-game pose test.
"""
import contextlib
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

ROOT=Path(__file__).resolve().parents[1]
LIBRARY=Path(os.environ.get('CHLOE_POSE_LIBRARY',str(ROOT.parent/'PoseLibrary')))
sys.path.insert(0,str(LIBRARY))
import chloe_pose_bridge as bridge
bridge.PIPE_PREFIX='UnchartedPhotoStudio.PoseBridge.fixture.'  # Never address a running game.

FIXTURE=ROOT/'build/pose_bridge_tests/pose_library_bridge_fixture.exe'
MANAGER=Path(r'C:\Local Apps\Personal Pose Manager\native')


@contextlib.contextmanager
def server(mode=0):
    with tempfile.TemporaryDirectory(prefix='pose-bridge-test-') as folder:
        record=Path(folder)/'fixture.pose'
        process=subprocess.Popen([str(FIXTURE),str(mode),str(record)],stdout=subprocess.PIPE,
            text=True,creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            if process.stdout.readline().strip()!='ready':raise AssertionError('Fixture did not start')
            yield record.read_text(encoding='utf-8')
        finally:
            process.terminate();process.wait(timeout=5);process.stdout.close()


def send(record,**changes):
    fields=dict(epoch=7,selected=-1,revision=0);fields.update(changes)
    return bridge.exchange('CHLOE_POSE_BRIDGE 1 APPLY {epoch} {selected} {revision}\n'.format(**fields)+record,8)


class BridgeTests(unittest.TestCase):
    def test_absent(self):
        start=time.monotonic()
        self.assertEqual(bridge.status()['code'],'connection_unavailable')
        self.assertLess(time.monotonic()-start,1.5)

    def test_discovery_gap_between_render_ticks(self):
        with server():
            self.assertTrue(bridge.status()['ready'])
            original=os.listdir
            calls=0
            def transient_listing(path):
                nonlocal calls
                calls+=1
                return [] if calls<=2 else original(path)
            with mock.patch.object(bridge.os,'listdir',side_effect=transient_listing):
                self.assertTrue(bridge.status()['ready'])
            self.assertGreaterEqual(calls,3)

    def test_real_pipe_and_acknowledgment(self):
        with server() as record:
            self.assertTrue(bridge.status()['ready'])
            start=time.monotonic();reply=send(record)
            self.assertTrue(reply['ok'],reply);self.assertGreater(time.monotonic()-start,.19)
            self.assertEqual(reply['code'],'applied')
            self.assertTrue(bridge.status()['ready'])  # Client close/reconnect.

    def test_errors_never_report_application(self):
        for mode,expected in [(1,'not_frozen'),(2,'busy'),(3,'unsupported_pose'),(4,'stale_actor'),(5,'timeout')]:
            with self.subTest(mode=mode),server(mode) as record:
                reply=send(record);self.assertFalse(reply['ok']);self.assertEqual(reply['code'],expected)

    def test_stale_and_malformed(self):
        with server() as record:
            self.assertEqual(send(record,revision=1)['code'],'stale_actor')
            self.assertEqual(send(record,epoch=6)['code'],'stale_actor')
            self.assertEqual(send(record.replace('JOINT 2 ','JOINT 999 ',1))['code'],'unsupported_pose')
            self.assertEqual(bridge.exchange('CHLOE_POSE_BRIDGE 2 STATUS\n')['code'],'invalid_request')
            self.assertTrue(bridge.status()['ready'])

    def test_actual_manager_embedded_transport(self):
        if not (MANAGER/'python/python.exe').is_file():self.skipTest('Personal Pose Manager not installed')
        with server(),tempfile.TemporaryDirectory() as folder:
            worker=Path(folder)/'fixture_client.py'
            worker.write_text('import sys\nsys.path.insert(0,'+repr(str(LIBRARY))+')\nimport chloe_pose_bridge as bridge\nbridge.PIPE_PREFIX='+repr(bridge.PIPE_PREFIX)+'\nsys.exit(bridge.main())\n')
            code='import sys,json;from pathlib import Path;sys.path.insert(0,sys.argv[1]);import pose_targets;pose_targets.COMPANION_WORKER=Path(sys.argv[2]);print(json.dumps(pose_targets.run_companion(["status"],8)))'
            result=subprocess.run([str(MANAGER/'python/python.exe'),'-B','-c',code,str(MANAGER),str(worker)],
                capture_output=True,text=True,encoding='utf-8',timeout=10,creationflags=subprocess.CREATE_NO_WINDOW)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertTrue(json.loads(result.stdout)['ready'])

    def test_request_validation(self):
        with tempfile.TemporaryDirectory() as folder:
            request=Path(folder)/'request.json'
            request.write_text(json.dumps(dict(schema=1,source_generation='Genesis 8',source_sex='Female',pose_scope='full_body')))
            with self.assertRaisesRegex(ValueError,'Genesis 9'):bridge.load_request(request)

    def test_original_g9_conversion_and_native_consumption(self):
        manifest=json.loads((LIBRARY/'library-manifest.json').read_text(encoding='utf-8-sig'))
        source=next(p for p in manifest['poses'] if 'Standing Essentials' in p['source_file'])
        digest=hashlib.sha256(Path(source['source_file']).read_bytes()).hexdigest()
        with tempfile.TemporaryDirectory() as folder:
            request=Path(folder)/'request.json';record=Path(folder)/'converted.pose'
            request.write_text(json.dumps(dict(schema=1,source_file=source['source_file'],source_sha256=digest,
                source_generation='Genesis 9',source_sex='Female',pose_scope='full_body')))
            converted=bridge.convert(request)
            record.write_text(converted['record'],encoding='utf-8')
            self.assertEqual(converted['record'].count('\nJOINT '),70)
            result=subprocess.run([str(ROOT/'build/body_pose_tests/body_pose_runtime_tests.exe'),str(record)],
                capture_output=True,text=True,timeout=20,creationflags=subprocess.CREATE_NO_WINDOW)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertEqual(hashlib.sha256(Path(source['source_file']).read_bytes()).hexdigest(),digest)


if __name__=='__main__':unittest.main()
