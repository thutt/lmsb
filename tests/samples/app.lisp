;;;; Copyright (c) 2026 Logic Magicians Software
;;;;
;;;; lmsb is free software: you can redistribute it and/or modify it under
;;;; the terms of the GNU General Public License as published by the Free
;;;; Software Foundation, either version 3 of the License, or (at your option)
;;;; any later version.
;;;;
;;;; lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
;;;; WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
;;;; FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
;;;; details.
;;;;
;;;; You should have received a copy of the GNU General Public License along
;;;; with lmsb.  If not, see <https://www.gnu.org/licenses/>.

;;;; A small inventory program in Common Lisp.

#|
The block comments nest: #| inner |# and they may hold ( parentheses.
|#

(defpackage :inventory
  (:use :common-lisp)
  (:export #:make-item #:total-value))

(in-package :inventory)

(defvar *items* nil)
(defparameter *tax-rate* 0.25d0)
(defconstant +limit+ 1/2)

(defstruct (item (:constructor make-item (name price &optional (count 1))))
  name
  price
  (count 1 :type integer))

(defclass shelf ()
  ((slots :initarg :slots :accessor shelf-slots)
    (label :initform "none")))

(define-condition out-of-stock (error)
  ((name :initarg :name :reader stock-name)))

(defgeneric describe-item (item stream)
  (:documentation "Write a description of ITEM."))

(defmethod describe-item ((item item) stream)
  (format stream "~a: ~a (~d)~%" (item-name item) (item-price item)
    (item-count item)))

(defmacro with-items ((var) &body body)
  `(dolist (,var *items*)
    ,@body))

(defun total-value (items)
  "Return the value of ITEMS.
Each item counts once."
  (let ((sum 0))
    (dolist (item items)
      (when (and (item-price item) (> (item-count item) 0))
        (incf sum (* (item-price item) (item-count item)))))
    (if (zerop sum)
      0
      (* sum (+ 1 *tax-rate*)))))

(defun (setf item-label) (value item)
  (setf (getf (item-plist item) :label) value))

(defun find-item (name &key (test #'string=) (items *items*))
  (cond ((null items)
      (error 'out-of-stock :name name))
    ((funcall test name (item-name (first items)))
      (first items))
    (t
      (find-item name :test test :items (rest items)))))

(defun show (&rest args)
  (loop for x in args
    do (print x)
    finally (return #\Newline))
  (format t "~a ~a ~a" #\a #\Space #\()
  (list 'a '(b c) :key |odd symbol| #x1F -12 +3 1.5e3 "done"))
