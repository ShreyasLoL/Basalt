from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from scripts.axiom.archive import inspect, publish, read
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
            self.assertEqual(inspect(root,{},0,{}),(None,'pending',0))
            (path/'0').mkdir(parents=True)
            self.assertEqual(inspect(root,{},0,{}),(None,'interrupted',1))
            (path/'2').mkdir()
            with self.assertRaisesRegex(ValueError, 'missing intermediate'):
                inspect(root,{},0,{})

    def test_structured_error_omits_prior_transactions(self):
        raw = BytesIO(b'private transaction\n{"kind":"failed","step":20,"reason":"ORDER_CAPACITY"}\r\n')
        raw.seek(0,2)
        self.assertEqual(failure_reason(raw,b''), 'ORDER_CAPACITY at step 20')
        self.assertNotIn('transaction',failure_reason(BytesIO(b'transaction'),b''))
