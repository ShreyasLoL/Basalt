from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from scripts.axiom.archive import Inspection, identity, inspect, publish, read
from scripts.axiom.run import failure_reason


class Publication(unittest.TestCase):
    def test_immutable_publication_and_canonical_json(self):
        with TemporaryDirectory() as tmp:
            p = Path(tmp)/'run.json'
            publish(p, dict(id=3))
            with self.assertRaises(ValueError):
                publish(p, dict(id=4))
            self.assertEqual(read(p),dict(id=3))
            p.write_text('{"id":2,"id":3}')
            with self.assertRaises(ValueError):
                read(p)

    def test_interrupted_and_noncontiguous_slots(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            path = root/'0000'
            self.assertEqual(inspect(root,{},0,{}),Inspection('pending',0))
            (path/'0').mkdir(parents=True)
            self.assertEqual(inspect(root,{},0,{}),Inspection('interrupted',1))
            (path/'2').mkdir()
            with self.assertRaisesRegex(ValueError, 'missing intermediate'):
                inspect(root,{},0,{})

    def test_interruption_after_failure_does_not_reuse_a_stale_marker(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            first = root/'0000'/'0'
            first.mkdir(parents=True)
            record = dict(schema=1, identity=identity({},0,{}), job={}, status='failed',
                          source=dict(revision='local',dirty=False), wall_ms=1, error='failed')
            publish(first/'run.json', record)
            self.assertEqual(inspect(root,{},0,{}), Inspection('failed',1,record))
            (root/'0000'/'1').mkdir()
            self.assertEqual(inspect(root,{},0,{}), Inspection('interrupted',2))

    def test_structured_error_omits_prior_transactions(self):
        raw = BytesIO(b'private transaction\n{"kind":"failed","step":20,"reason":"ORDER_CAPACITY"}\r\n')
        raw.seek(0,2)
        self.assertEqual(failure_reason(raw,b''), 'ORDER_CAPACITY at step 20')
        self.assertNotIn('transaction',failure_reason(BytesIO(b'transaction'),b''))

    def test_publish_cleans_up_temp_file_on_serialization_failure(self):
        with TemporaryDirectory() as tmp:
            p = Path(tmp)/'bad.json'
            with self.assertRaises(ValueError):
                publish(p, dict(x=float('nan')))
            self.assertEqual(list(Path(tmp).iterdir()), [])
