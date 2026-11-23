.PHONY: check corpus
check:
	python3 -m unittest discover -s tests -v
corpus:
	python3 make_corpus.py corpus
