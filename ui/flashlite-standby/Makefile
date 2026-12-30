# SPDX-License-Identifier: MIT
.PHONY: check corpus standby
check:
	python3 -m unittest discover -s tests -v
corpus:
	python3 make_corpus.py corpus
standby:
	python3 make_standby.py standby
